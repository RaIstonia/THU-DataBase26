#include "storage.hpp"

namespace tinydb {

namespace {

const uint32_t MAGIC = 0x54444246;
const uint32_t FILE_HDR = 32;

struct FHeader {
    uint32_t magic = MAGIC;
    uint32_t version = 1;
    uint32_t pages = 0;
    uint32_t reserved = 0;
    uint64_t a = 0;
    uint64_t b = 0;
};

struct PHeader {
    uint16_t slots = 0;
    uint16_t free_start = sizeof(PHeader);
    uint16_t free_end = TableFile::PAGE_SIZE;
    uint16_t reserved = 0;
};

struct Slot {
    uint16_t off = 0;
    uint16_t len = 0;
    uint8_t active = 0;
    uint8_t pad[3] = {0, 0, 0};
};

PHeader ph(const std::vector<char>& p)
{
    PHeader h;
    std::memcpy(&h, p.data(), sizeof(h));
    return h;
}

void setph(std::vector<char>& p, const PHeader& h)
{
    std::memcpy(p.data(), &h, sizeof(h));
}

Slot slotAt(const std::vector<char>& p, uint16_t i)
{
    Slot s;
    std::memcpy(&s, p.data() + sizeof(PHeader) + i * sizeof(Slot), sizeof(s));
    return s;
}

void setSlot(std::vector<char>& p, uint16_t i, const Slot& s)
{
    std::memcpy(p.data() + sizeof(PHeader) + i * sizeof(Slot), &s, sizeof(s));
}

void initPage(std::vector<char>& p)
{
    p.assign(TableFile::PAGE_SIZE, 0);
    PHeader h;
    setph(p, h);
}

void compact(std::vector<char>& p)
{
    PHeader h = ph(p);
    uint16_t end = TableFile::PAGE_SIZE;
    std::vector<std::pair<uint16_t, std::vector<char>>> keep;

    for (uint16_t i = 0; i < h.slots; i++) {
        Slot s = slotAt(p, i);
        if (s.active && s.len) {
            std::vector<char> r(s.len);
            std::memcpy(r.data(), p.data() + s.off, s.len);
            keep.push_back({i, r});
        }
    }

    for (size_t i = 0; i < keep.size(); i++) {
        end -= (uint16_t)keep[i].second.size();
        std::memcpy(p.data() + end, keep[i].second.data(), keep[i].second.size());

        Slot s = slotAt(p, keep[i].first);
        s.off = end;
        s.len = (uint16_t)keep[i].second.size();
        setSlot(p, keep[i].first, s);
    }

    h.free_end = end;
    h.free_start = sizeof(PHeader) + h.slots * sizeof(Slot);
    setph(p, h);
}

int insertPage(std::vector<char>& p, const std::vector<char>& rec)
{
    if (rec.size() > 65535) {
        return -1;
    }

    PHeader h = ph(p);
    int reuse = -1;
    for (uint16_t i = 0; i < h.slots; i++) {
        Slot s = slotAt(p, i);
        if (!s.active) {
            reuse = i;
            break;
        }
    }

    uint32_t need = (uint32_t)rec.size();
    if (reuse < 0) {
        need += sizeof(Slot);
    }
    if (h.free_end < h.free_start || h.free_end - h.free_start < need) {
        compact(p);
        h = ph(p);
    }
    if (h.free_end < h.free_start || h.free_end - h.free_start < need) {
        return -1;
    }

    uint16_t idx;
    if (reuse >= 0) {
        idx = (uint16_t)reuse;
    } else {
        idx = h.slots++;
        h.free_start += sizeof(Slot);
    }

    h.free_end -= (uint16_t)rec.size();
    std::memcpy(p.data() + h.free_end, rec.data(), rec.size());

    Slot s;
    s.off = h.free_end;
    s.len = (uint16_t)rec.size();
    s.active = 1;
    setSlot(p, idx, s);
    setph(p, h);
    return idx;
}

bool readFH(std::fstream& f, FHeader& h)
{
    f.seekg(0);
    if (!f.read((char*)&h, sizeof(h))) {
        return false;
    }
    return h.magic == MAGIC;
}

bool readFH(std::ifstream& f, FHeader& h)
{
    f.seekg(0);
    if (!f.read((char*)&h, sizeof(h))) {
        return false;
    }
    return h.magic == MAGIC;
}

void writeFH(std::fstream& f, const FHeader& h)
{
    f.seekp(0);
    f.write((char*)&h, sizeof(h));
}

bool readPg(std::fstream& f, uint32_t id, std::vector<char>& p)
{
    p.resize(TableFile::PAGE_SIZE);
    f.seekg(FILE_HDR + (uint64_t)id * TableFile::PAGE_SIZE);
    return (bool)f.read(p.data(), p.size());
}

bool readPg(std::ifstream& f, uint32_t id, std::vector<char>& p)
{
    p.resize(TableFile::PAGE_SIZE);
    f.seekg(FILE_HDR + (uint64_t)id * TableFile::PAGE_SIZE);
    return (bool)f.read(p.data(), p.size());
}

void writePg(std::fstream& f, uint32_t id, const std::vector<char>& p)
{
    f.seekp(FILE_HDR + (uint64_t)id * TableFile::PAGE_SIZE);
    f.write(p.data(), p.size());
}

}

RowCursor::RowCursor(const std::filesystem::path& path)
{
    pages_ = 0;
    page_id_ = 0;
    slot_id_ = 0;
    slot_count_ = 0;
    open_ok_ = false;

    in_.open(path, std::ios::binary);
    if (!in_) {
        return;
    }

    FHeader h;
    if (!readFH(in_, h)) {
        return;
    }

    pages_ = h.pages;
    open_ok_ = true;
    if (pages_ == 0) {
        return;
    }
    if (!loadPage(0)) {
        open_ok_ = false;
    }
}

bool RowCursor::loadPage(uint32_t id)
{
    if (!readPg(in_, id, page_)) {
        return false;
    }

    PHeader h = ph(page_);
    page_id_ = id;
    slot_id_ = 0;
    slot_count_ = h.slots;
    return true;
}

bool RowCursor::next(RID& rid, std::vector<char>& rec)
{
    if (!open_ok_) {
        return false;
    }

    while (page_id_ < pages_) {
        while (slot_id_ < slot_count_) {
            Slot s = slotAt(page_, slot_id_);
            uint16_t cur = slot_id_;
            slot_id_++;
            if (!s.active || !s.len) {
                continue;
            }
            if ((size_t)s.off + s.len > page_.size()) {
                continue;
            }
            rid.page = page_id_;
            rid.slot = cur;
            rec.assign(page_.begin() + s.off, page_.begin() + s.off + s.len);
            return true;
        }
        uint32_t next_page = page_id_ + 1;
        if (next_page >= pages_) {
            return false;
        }
        if (!loadPage(next_page)) {
            return false;
        }
    }
    return false;
}

bool TableFile::create(const std::filesystem::path& p)
{
    std::ofstream o(p, std::ios::binary | std::ios::trunc);
    if (!o) {
        return false;
    }

    FHeader h;
    h.pages = 1;
    o.write((char*)&h, sizeof(h));
    std::vector<char> pg;
    initPage(pg);
    o.write(pg.data(), pg.size());
    return (bool)o;
}

bool TableFile::exists(const std::filesystem::path& p)
{
    return std::filesystem::exists(p);
}

RID TableFile::insert(const std::vector<char>& rec)
{
    std::fstream f(path_, std::ios::binary | std::ios::in | std::ios::out);
    if (!f) {
        throw std::runtime_error("table file open failed");
    }

    FHeader h;
    if (!readFH(f, h)) {
        throw std::runtime_error("bad table file");
    }

    std::vector<char> p;
    for (uint32_t id = h.pages; id > 0; --id) {
        uint32_t page = id - 1;
        if (!readPg(f, page, p)) {
            continue;
        }
        int s = insertPage(p, rec);
        if (s >= 0) {
            writePg(f, page, p);
            f.flush();
            RID rid;
            rid.page = page;
            rid.slot = (uint16_t)s;
            return rid;
        }
    }

    initPage(p);
    int s = insertPage(p, rec);
    if (s < 0) {
        throw std::runtime_error("record too large");
    }

    uint32_t id = h.pages++;
    writeFH(f, h);
    writePg(f, id, p);
    f.flush();
    RID rid;
    rid.page = id;
    rid.slot = (uint16_t)s;
    return rid;
}

bool TableFile::get(RID rid, std::vector<char>& rec) const
{
    std::ifstream f(path_, std::ios::binary);
    if (!f) {
        return false;
    }

    FHeader h;
    if (!readFH(f, h) || rid.page >= h.pages) {
        return false;
    }

    std::vector<char> p;
    if (!readPg(f, rid.page, p)) {
        return false;
    }

    PHeader hh = ph(p);
    if (rid.slot >= hh.slots) {
        return false;
    }

    Slot s = slotAt(p, rid.slot);
    if (!s.active || !s.len || s.off + s.len > p.size()) {
        return false;
    }

    rec.assign(p.begin() + s.off, p.begin() + s.off + s.len);
    return true;
}

bool TableFile::erase(RID rid)
{
    std::fstream f(path_, std::ios::binary | std::ios::in | std::ios::out);
    if (!f) {
        return false;
    }

    FHeader h;
    if (!readFH(f, h) || rid.page >= h.pages) {
        return false;
    }

    std::vector<char> p;
    if (!readPg(f, rid.page, p)) {
        return false;
    }

    PHeader hh = ph(p);
    if (rid.slot >= hh.slots) {
        return false;
    }

    Slot s = slotAt(p, rid.slot);
    if (!s.active) {
        return false;
    }

    s.active = 0;
    setSlot(p, rid.slot, s);
    writePg(f, rid.page, p);
    f.flush();
    return true;
}

RID TableFile::update(RID rid, const std::vector<char>& rec)
{
    std::fstream f(path_, std::ios::binary | std::ios::in | std::ios::out);
    if (f) {
        FHeader h;
        if (readFH(f, h) && rid.page < h.pages) {
            std::vector<char> p;
            if (readPg(f, rid.page, p)) {
                PHeader hh = ph(p);
                if (rid.slot < hh.slots) {
                    Slot s = slotAt(p, rid.slot);
                    if (s.active && rec.size() <= s.len) {
                        std::memcpy(p.data() + s.off, rec.data(), rec.size());
                        s.len = (uint16_t)rec.size();
                        setSlot(p, rid.slot, s);
                        writePg(f, rid.page, p);
                        f.flush();
                        return rid;
                    }
                }
            }
        }
    }

    RID nr = insert(rec);
    erase(rid);
    return nr;
}

uint64_t TableFile::activeCount() const
{
    RowCursor cur(path_);
    RID rid;
    std::vector<char> raw;
    uint64_t n = 0;
    while (cur.next(rid, raw)) {
        n++;
    }
    return n;
}

TableFile::Appender::Appender(const std::filesystem::path& p)
{
    path_ = p;
    pages_ = 0;
    cur_ = 0;
    page_.assign(PAGE_SIZE, 0);
    dirty_ = false;

    f_.open(path_, std::ios::binary | std::ios::in | std::ios::out);
    if (!f_) {
        throw std::runtime_error("table file open failed");
    }

    FHeader h;
    if (!readFH(f_, h)) {
        throw std::runtime_error("bad table file");
    }

    pages_ = h.pages;
    if (pages_) {
        cur_ = pages_ - 1;
        readPg(f_, cur_, page_);
    } else {
        initPage(page_);
        pages_ = 1;
        dirty_ = true;
    }
}

TableFile::Appender::~Appender()
{
    try {
        flush();
    } catch (...) {
    }
}

void TableFile::Appender::writeHeader()
{
    FHeader h;
    h.pages = pages_;
    writeFH(f_, h);
}

void TableFile::Appender::writePage()
{
    if (dirty_) {
        writePg(f_, cur_, page_);
        dirty_ = false;
    }
}

RID TableFile::Appender::append(const std::vector<char>& rec)
{
    int s = insertPage(page_, rec);
    if (s < 0) {
        writePage();
        cur_ = pages_++;
        initPage(page_);
        s = insertPage(page_, rec);
        if (s < 0) {
            throw std::runtime_error("record too large");
        }
        writeHeader();
    }

    dirty_ = true;
    RID rid;
    rid.page = cur_;
    rid.slot = (uint16_t)s;
    return rid;
}

void TableFile::Appender::flush()
{
    if (!f_) {
        return;
    }

    writePage();
    writeHeader();
    f_.flush();
}

}
