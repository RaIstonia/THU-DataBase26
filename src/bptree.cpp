#include "bptree.hpp"

namespace tinydb {

namespace {

const std::vector<int64_t>* sort_keys;
const std::vector<uint32_t>* sort_pages;
const std::vector<uint16_t>* sort_slots;
uint32_t sort_kc;

bool flatKeyLess(uint32_t ia, uint32_t ib)
{
    const int64_t* a = sort_keys->data() + (size_t)ia * sort_kc;
    const int64_t* b = sort_keys->data() + (size_t)ib * sort_kc;
    for (uint32_t i = 0; i < sort_kc; i++) {
        if (a[i] != b[i]) return a[i] < b[i];
    }
    if ((*sort_pages)[ia] != (*sort_pages)[ib]) return (*sort_pages)[ia] < (*sort_pages)[ib];
    return (*sort_slots)[ia] < (*sort_slots)[ib];
}

struct Desc {
    uint32_t page;
    int64_t first[10];
};

void copyKey(int64_t* dst, const int64_t* src, uint32_t kc)
{
    std::memcpy(dst, src, kc * 8);
    for (uint32_t i = kc; i < 10; i++) dst[i] = 0;
}

uint32_t appendPage(std::ofstream& o, uint32_t& page_count, const std::vector<char>& page)
{
    uint32_t id = page_count++;
    o.seekp(64 + (uint64_t)id * 4096);
    o.write(page.data(), page.size());
    return id;
}

}

bool BPlusTree::create(const std::filesystem::path& path, uint32_t kc)
{
    if (kc == 0 || kc > 10) return false;
    std::ofstream o(path, std::ios::binary | std::ios::trunc);
    if (!o) return false;
    Header h;
    h.key_count = kc;
    o.write((char*)&h, sizeof(h));
    std::vector<char> p(PAGE, 0);
    p[0] = 1;
    uint16_t z = 0;
    std::memcpy(p.data() + 2, &z, 2);
    uint32_t none = NONE;
    std::memcpy(p.data() + 4, &none, 4);
    o.write(p.data(), p.size());
    return (bool)o;
}

bool BPlusTree::bulkBuildFlat(const std::filesystem::path& path, uint32_t kc,
                              const std::vector<int64_t>& keys,
                              const std::vector<uint32_t>& pages,
                              const std::vector<uint16_t>& slots)
{
    if (kc == 0 || kc > 10) return false;
    const size_t n = pages.size();
    if (slots.size() != n || keys.size() != n * kc) return false;

    std::vector<uint32_t> order(n);
    for (size_t i = 0; i < n; i++) order[i] = (uint32_t)i;
    sort_keys = &keys;
    sort_pages = &pages;
    sort_slots = &slots;
    sort_kc = kc;
    std::sort(order.begin(), order.end(), flatKeyLess);

    Header h;
    h.key_count = kc;
    h.pages = 0;
    h.root = 0;
    std::ofstream o(path, std::ios::binary | std::ios::trunc);
    if (!o) return false;
    o.write((char*)&h, sizeof(h));

    size_t leafCap = (PAGE - 16) / (kc * 8 + 8);
    if (leafCap < 2) return false;

    std::vector<Desc> level;
    if (n == 0) {
        std::vector<char> p(PAGE, 0);
        p[0] = 1;
        uint32_t none = NONE;
        std::memcpy(p.data() + 4, &none, 4);
        Desc d;
        std::memset(&d, 0, sizeof(d));
        d.page = appendPage(o, h.pages, p);
        level.push_back(d);
    } else {
        size_t chunks = (n + leafCap - 1) / leafCap;
        level.reserve(chunks);
        for (size_t c = 0; c < chunks; c++) {
            size_t a = c * leafCap;
            size_t b = std::min(n, a + leafCap);
            std::vector<char> p(PAGE, 0);
            p[0] = 1;
            uint16_t cnt = (uint16_t)(b - a);
            std::memcpy(p.data() + 2, &cnt, 2);
            uint32_t next = NONE;
            if (c + 1 < chunks) next = (uint32_t)(c + 1);
            std::memcpy(p.data() + 4, &next, 4);
            size_t pos = 16;
            for (size_t i = a; i < b; i++) {
                uint32_t idx = order[i];
                std::memcpy(p.data() + pos, keys.data() + (size_t)idx * kc, kc * 8);
                pos += kc * 8;
                std::memcpy(p.data() + pos, &pages[idx], 4);
                pos += 4;
                std::memcpy(p.data() + pos, &slots[idx], 2);
                pos += 4;
            }
            Desc d;
            std::memset(&d, 0, sizeof(d));
            d.page = appendPage(o, h.pages, p);
            copyKey(d.first, keys.data() + (size_t)order[a] * kc, kc);
            level.push_back(d);
        }
    }

    size_t intCap = (PAGE - 20) / (kc * 8 + 4);
    if (intCap < 2) return false;
    while (level.size() > 1) {
        std::vector<Desc> next;
        size_t childCap = intCap + 1;
        next.reserve((level.size() + childCap - 1) / childCap);
        for (size_t a = 0; a < level.size(); a += childCap) {
            size_t b = std::min(level.size(), a + childCap);
            std::vector<char> p(PAGE, 0);
            uint16_t cnt = (uint16_t)(b - a - 1);
            std::memcpy(p.data() + 2, &cnt, 2);
            uint32_t none = NONE;
            std::memcpy(p.data() + 4, &none, 4);
            size_t pos = 16;
            for (size_t i = a; i < b; i++) {
                std::memcpy(p.data() + pos, &level[i].page, 4);
                pos += 4;
            }
            for (size_t i = a + 1; i < b; i++) {
                std::memcpy(p.data() + pos, level[i].first, kc * 8);
                pos += kc * 8;
            }
            Desc d;
            std::memset(&d, 0, sizeof(d));
            d.page = appendPage(o, h.pages, p);
            std::memcpy(d.first, level[a].first, sizeof(d.first));
            next.push_back(d);
        }
        level.swap(next);
    }
    h.root = level[0].page;
    o.seekp(0);
    o.write((char*)&h, sizeof(h));
    o.flush();
    return (bool)o;
}

bool BPlusTree::bulkBuild(const std::filesystem::path& path, uint32_t kc, std::vector<Entry> entries)
{
    std::vector<int64_t> keys;
    std::vector<uint32_t> pages;
    std::vector<uint16_t> slots;
    keys.reserve(entries.size() * kc);
    pages.reserve(entries.size());
    slots.reserve(entries.size());
    for (size_t i = 0; i < entries.size(); i++) {
        if (entries[i].key.size() != kc) return false;
        keys.insert(keys.end(), entries[i].key.begin(), entries[i].key.end());
        pages.push_back(entries[i].rid.page);
        slots.push_back(entries[i].rid.slot);
    }
    entries.clear();
    entries.shrink_to_fit();
    return bulkBuildFlat(path, kc, keys, pages, slots);
}

BPlusTree::BPlusTree(std::filesystem::path path, uint32_t kc)
{
    path_ = path;
    kc_ = kc;
    Header h = readHeader();
    if (h.magic != 0x54444249 || h.key_count != kc_) {
        throw std::runtime_error("bad index file");
    }
}

BPlusTree::Header BPlusTree::readHeader() const
{
    Header h;
    std::ifstream f(path_, std::ios::binary);
    if (!f) return {};
    f.read((char*)&h, sizeof(h));
    return h;
}

void BPlusTree::writeHeader(const Header& h) const
{
    std::fstream f(path_, std::ios::binary | std::ios::in | std::ios::out);
    f.seekp(0);
    f.write((char*)&h, sizeof(h));
    f.flush();
}

int BPlusTree::cmp(const std::vector<int64_t>& a, const std::vector<int64_t>& b) const
{
    for (size_t i = 0; i < kc_; i++) {
        if (a[i] < b[i]) return -1;
        if (a[i] > b[i]) return 1;
    }
    return 0;
}

size_t BPlusTree::maxLeaf() const
{
    return (PAGE - 16) / (kc_ * 8 + 8);
}

size_t BPlusTree::maxInternal() const
{
    return (PAGE - 20) / (kc_ * 8 + 4);
}

BPlusTree::Node BPlusTree::readNode(uint32_t id) const
{
    std::ifstream f(path_, std::ios::binary);
    if (!f) throw std::runtime_error("index open failed");
    f.seekg(HDR + (uint64_t)id * PAGE);
    std::vector<char> p(PAGE);
    if (!f.read(p.data(), p.size())) throw std::runtime_error("index page read failed");

    Node n;
    n.leaf = p[0];
    uint16_t c = 0;
    std::memcpy(&c, p.data() + 2, 2);
    std::memcpy(&n.next, p.data() + 4, 4);
    size_t pos = 16;
    if (n.leaf) {
        for (uint16_t j = 0; j < c; j++) {
            std::vector<int64_t> k(kc_);
            for (uint32_t i = 0; i < kc_; i++) {
                std::memcpy(&k[i], p.data() + pos, 8);
                pos += 8;
            }
            RID r;
            std::memcpy(&r.page, p.data() + pos, 4);
            pos += 4;
            std::memcpy(&r.slot, p.data() + pos, 2);
            pos += 4;
            n.keys.push_back(k);
            n.rids.push_back(r);
        }
    } else {
        n.children.resize(c + 1);
        for (uint16_t i = 0; i < c + 1; i++) {
            std::memcpy(&n.children[i], p.data() + pos, 4);
            pos += 4;
        }
        for (uint16_t j = 0; j < c; j++) {
            std::vector<int64_t> k(kc_);
            for (uint32_t i = 0; i < kc_; i++) {
                std::memcpy(&k[i], p.data() + pos, 8);
                pos += 8;
            }
            n.keys.push_back(k);
        }
    }
    return n;
}

void BPlusTree::writeNode(uint32_t id, const Node& n) const
{
    std::vector<char> p(PAGE, 0);
    if (n.leaf) p[0] = 1;
    else p[0] = 0;
    uint16_t c = (uint16_t)n.keys.size();
    std::memcpy(p.data() + 2, &c, 2);
    std::memcpy(p.data() + 4, &n.next, 4);
    size_t pos = 16;
    if (n.leaf) {
        for (size_t j = 0; j < n.keys.size(); j++) {
            for (size_t i = 0; i < n.keys[j].size(); i++) {
                int64_t x = n.keys[j][i];
                std::memcpy(p.data() + pos, &x, 8);
                pos += 8;
            }
            std::memcpy(p.data() + pos, &n.rids[j].page, 4);
            pos += 4;
            std::memcpy(p.data() + pos, &n.rids[j].slot, 2);
            pos += 4;
        }
    } else {
        for (size_t i = 0; i < n.children.size(); i++) {
            uint32_t ch = n.children[i];
            std::memcpy(p.data() + pos, &ch, 4);
            pos += 4;
        }
        for (size_t ki = 0; ki < n.keys.size(); ki++) {
            for (size_t i = 0; i < n.keys[ki].size(); i++) {
                int64_t x = n.keys[ki][i];
                std::memcpy(p.data() + pos, &x, 8);
                pos += 8;
            }
        }
    }
    if (pos > PAGE) throw std::runtime_error("index node overflow");

    std::fstream f(path_, std::ios::binary | std::ios::in | std::ios::out);
    f.seekp(HDR + (uint64_t)id * PAGE);
    f.write(p.data(), p.size());
    f.flush();
}

uint32_t BPlusTree::alloc(Node n)
{
    Header h = readHeader();
    uint32_t id = h.pages++;
    writeHeader(h);
    std::fstream f(path_, std::ios::binary | std::ios::in | std::ios::out);
    std::vector<char> z(PAGE, 0);
    f.seekp(HDR + (uint64_t)id * PAGE);
    f.write(z.data(), z.size());
    f.flush();
    writeNode(id, n);
    return id;
}

uint32_t BPlusTree::leafFor(const std::vector<int64_t>& key, std::vector<uint32_t>* path, bool upper) const
{
    Header h = readHeader();
    uint32_t id = h.root;
    while (true) {
        Node n = readNode(id);
        if (n.leaf) return id;
        if (path) path->push_back(id);
        size_t j = 0;
        if (upper) {
            while (j < n.keys.size() && cmp(key, n.keys[j]) >= 0) j++;
        } else {
            while (j < n.keys.size() && cmp(key, n.keys[j]) > 0) j++;
        }
        id = n.children[j];
    }
}

void BPlusTree::insert(const std::vector<int64_t>& key, RID rid)
{
    if (key.size() != kc_) throw std::runtime_error("bad index key");
    std::vector<uint32_t> path;
    uint32_t id = leafFor(key, &path, true);
    Node n = readNode(id);
    size_t pos = 0;
    while (pos < n.keys.size()) {
        int c = cmp(n.keys[pos], key);
        if (c < 0) {
            pos++;
            continue;
        }
        if (c > 0) break;
        if (n.rids[pos].page < rid.page) {
            pos++;
            continue;
        }
        if (n.rids[pos].page == rid.page && n.rids[pos].slot < rid.slot) {
            pos++;
            continue;
        }
        break;
    }

    n.keys.insert(n.keys.begin() + pos, key);
    n.rids.insert(n.rids.begin() + pos, rid);
    if (n.keys.size() <= maxLeaf()) {
        writeNode(id, n);
        return;
    }

    size_t mid = n.keys.size() / 2;
    Node r;
    r.leaf = true;
    r.next = n.next;
    r.keys.assign(n.keys.begin() + mid, n.keys.end());
    r.rids.assign(n.rids.begin() + mid, n.rids.end());
    n.keys.resize(mid);
    n.rids.resize(mid);
    uint32_t ridp = alloc(r);
    n.next = ridp;
    writeNode(id, n);
    insertParent(id, r.keys.front(), ridp, path);
}

void BPlusTree::insertParent(uint32_t left, const std::vector<int64_t>& sep, uint32_t right, std::vector<uint32_t> path)
{
    if (path.empty()) {
        Node root;
        root.leaf = false;
        root.keys.push_back(sep);
        root.children.push_back(left);
        root.children.push_back(right);
        uint32_t r = alloc(root);
        Header h = readHeader();
        h.root = r;
        writeHeader(h);
        return;
    }
    uint32_t pid = path.back();
    path.pop_back();
    Node p = readNode(pid);
    size_t idx = 0;
    while (idx < p.children.size() && p.children[idx] != left) idx++;
    if (idx == p.children.size()) throw std::runtime_error("index parent broken");
    p.keys.insert(p.keys.begin() + idx, sep);
    p.children.insert(p.children.begin() + idx + 1, right);
    if (p.keys.size() <= maxInternal()) {
        writeNode(pid, p);
        return;
    }
    size_t mid = p.keys.size() / 2;
    std::vector<int64_t> promote = p.keys[mid];
    Node q;
    q.leaf = false;
    q.keys.assign(p.keys.begin() + mid + 1, p.keys.end());
    q.children.assign(p.children.begin() + mid + 1, p.children.end());
    p.keys.resize(mid);
    p.children.resize(mid + 1);
    uint32_t qid = alloc(q);
    writeNode(pid, p);
    insertParent(pid, promote, qid, path);
}

std::vector<RID> BPlusTree::findEqual(const std::vector<int64_t>& key) const
{
    std::vector<RID> out;
    if (key.size() != kc_) return out;
    uint32_t id = leafFor(key, nullptr, false);
    while (id != NONE) {
        Node n = readNode(id);
        bool passed = false;
        for (size_t i = 0; i < n.keys.size(); i++) {
            int c = cmp(n.keys[i], key);
            if (c == 0) {
                out.push_back(n.rids[i]);
            } else if (c > 0) {
                passed = true;
                break;
            }
        }
        if (passed || n.keys.empty() || cmp(n.keys.back(), key) > 0) break;
        if (n.next == NONE) break;
        id = n.next;
    }
    return out;
}

std::vector<RID> BPlusTree::findRange(int64_t low, bool li, int64_t high, bool hi) const
{
    std::vector<RID> out;
    if (kc_ != 1) return out;
    std::vector<int64_t> k;
    k.push_back(low);
    uint32_t id = leafFor(k, nullptr, false);
    while (id != NONE) {
        Node n = readNode(id);
        for (size_t i = 0; i < n.keys.size(); i++) {
            int64_t x = n.keys[i][0];
            if (x < low || (!li && x == low)) continue;
            if (x > high || (!hi && x == high)) return out;
            out.push_back(n.rids[i]);
        }
        id = n.next;
    }
    return out;
}

}
