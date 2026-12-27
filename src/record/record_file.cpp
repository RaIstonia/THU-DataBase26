#include "record/record_file.h"

#include <cstring>
#include <stdexcept>

using namespace std;

// 页头里各个字段的位置
const int SLOT_COUNT_POS = 0;
const int FREE_END_POS = 2;
const int SLOT_START = 4;
const int SLOT_SIZE = 4;

static int getShort(const char* p, int pos)
{
    unsigned short x;
    memcpy(&x, p + pos, 2);
    return x;
}

static void setShort(char* p, int pos, int value)
{
    unsigned short x = value;
    memcpy(p + pos, &x, 2);
}

// 第 i 个槽的偏移和长度
static int slotOffset(const char* p, int i)
{
    return getShort(p, SLOT_START + i * SLOT_SIZE);
}

static int slotLength(const char* p, int i)
{
    return getShort(p, SLOT_START + i * SLOT_SIZE + 2);
}

static void setSlot(char* p, int i, int offset, int length)
{
    setShort(p, SLOT_START + i * SLOT_SIZE, offset);
    setShort(p, SLOT_START + i * SLOT_SIZE + 2, length);
}

static void initPage(char* p)
{
    memset(p, 0, PAGE_SIZE);
    setShort(p, SLOT_COUNT_POS, 0);
    setShort(p, FREE_END_POS, PAGE_SIZE);
}

RecordFile::RecordFile(const string& path)
{
    file = new PageFile(path);
}

RecordFile::~RecordFile()
{
    delete file;
}

void RecordFile::create(const string& path)
{
    PageFile::create(path);
}

int RecordFile::pageCount()
{
    return file->pageCount();
}

long long RecordFile::recordCount()
{
    long long count = 0;
    for (int p = 0; p < file->pageCount(); p++) {
        file->readPage(p, page);
        int slots = getShort(page, SLOT_COUNT_POS);
        for (int i = 0; i < slots; i++) {
            if (slotLength(page, i) > 0) {
                count++;
            }
        }
    }
    return count;
}

int RecordFile::insertIntoPage(const vector<char>& rec)
{
    int slots = getShort(page, SLOT_COUNT_POS);
    int freeEnd = getShort(page, FREE_END_POS);

    // 先找有没有空槽可以重复用
    int slot = -1;
    for (int i = 0; i < slots; i++) {
        if (slotLength(page, i) == 0) {
            slot = i;
            break;
        }
    }

    int need = rec.size();
    if (slot == -1) {
        need += SLOT_SIZE;   // 要新开一个槽
    }
    int freeSpace = freeEnd - (SLOT_START + slots * SLOT_SIZE);
    if (freeSpace < need) {
        return -1;
    }

    if (slot == -1) {
        slot = slots;
        slots++;
        setShort(page, SLOT_COUNT_POS, slots);
    }
    freeEnd -= rec.size();
    memcpy(page + freeEnd, rec.data(), rec.size());
    setShort(page, FREE_END_POS, freeEnd);
    setSlot(page, slot, freeEnd, rec.size());
    return slot;
}

RID RecordFile::insert(const vector<char>& rec)
{
    if (rec.empty() || (int)rec.size() > PAGE_SIZE - SLOT_START - SLOT_SIZE) {
        throw runtime_error("record is too large");
    }

    RID rid;
    int n = file->pageCount();
    // 只试最后一页，放不下就开新页
    if (n > 0) {
        file->readPage(n - 1, page);
        int slot = insertIntoPage(rec);
        if (slot != -1) {
            file->writePage(n - 1, page);
            rid.page = n - 1;
            rid.slot = slot;
            return rid;
        }
    }

    initPage(page);
    int slot = insertIntoPage(rec);
    rid.page = file->appendPage(page);
    rid.slot = slot;
    return rid;
}

bool RecordFile::get(RID rid, vector<char>& rec)
{
    if (rid.page < 0 || rid.page >= file->pageCount()) {
        return false;
    }
    file->readPage(rid.page, page);
    if (rid.slot < 0 || rid.slot >= getShort(page, SLOT_COUNT_POS)) {
        return false;
    }

    int len = slotLength(page, rid.slot);
    if (len == 0) {
        return false;
    }
    int off = slotOffset(page, rid.slot);
    rec.assign(page + off, page + off + len);
    return true;
}

void RecordFile::erase(RID rid)
{
    file->readPage(rid.page, page);
    // 只把槽标记为空；记录占的空间不回收（简化）
    setSlot(page, rid.slot, 0, 0);
    file->writePage(rid.page, page);
}

RID RecordFile::update(RID rid, const vector<char>& rec)
{
    file->readPage(rid.page, page);
    int len = slotLength(page, rid.slot);

    if ((int)rec.size() <= len) {
        // 新记录不比原来长，直接原地覆盖
        int off = slotOffset(page, rid.slot);
        memcpy(page + off, rec.data(), rec.size());
        setSlot(page, rid.slot, off, rec.size());
        file->writePage(rid.page, page);
        return rid;
    }
    else {
        // 变长了放不下：删掉旧的，重新插入
        erase(rid);
        return insert(rec);
    }
}

void RecordFile::readAll(int pageId, vector<RID>& rids, vector<vector<char>>& recs)
{
    rids.clear();
    recs.clear();
    file->readPage(pageId, page);

    int slots = getShort(page, SLOT_COUNT_POS);
    for (int i = 0; i < slots; i++) {
        int len = slotLength(page, i);
        if (len == 0) {
            continue;
        }
        int off = slotOffset(page, i);

        RID rid;
        rid.page = pageId;
        rid.slot = i;
        rids.push_back(rid);
        recs.push_back(vector<char>(page + off, page + off + len));
    }
}
