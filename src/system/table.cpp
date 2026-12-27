#include "system/table.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>

using namespace std;

Table::Table(const string& d, const TableMeta& m, bool createFiles)
{
    dir = d;
    meta = m;
    if (createFiles) {
        RecordFile::create(dataPath());
        for (int i = 0; i < (int)meta.indexes.size(); i++) {
            BPlusTree::create(indexPath(meta.indexes[i].name), meta.indexes[i].columns.size());
        }
    }
    data = new RecordFile(dataPath());
    openIndexes();
}

Table::~Table()
{
    closeIndexes();
    delete data;
}

string Table::dataPath()
{
    return dir + "/" + toLower(meta.name) + ".dat";
}

string Table::indexPath(const string& indexName)
{
    return dir + "/" + toLower(meta.name) + "." + toLower(indexName) + ".idx";
}

void Table::openIndexes()
{
    closeIndexes();
    for (int i = 0; i < (int)meta.indexes.size(); i++) {
        trees.push_back(new BPlusTree(indexPath(meta.indexes[i].name)));

        // 顺便算好这个索引的每一列是表里的第几列，之后不用每次按名字找
        vector<int> pos;
        for (int j = 0; j < (int)meta.indexes[i].columns.size(); j++) {
            pos.push_back(meta.findColumn(meta.indexes[i].columns[j]));
        }
        keyPos.push_back(pos);
    }
}

void Table::closeIndexes()
{
    for (int i = 0; i < (int)trees.size(); i++) {
        delete trees[i];
    }
    trees.clear();
    keyPos.clear();
}

// ---------------- 一行 <-> 字节 ----------------
// 每一列：先 1 个字节表示是不是 NULL，不是 NULL 再跟值。
// INT、FLOAT 各 8 字节；VARCHAR、DATE 先 2 字节长度，再跟字符串本身（这就是"变长"）。

vector<char> Table::encodeRow(const Row& row)
{
    vector<char> buf;
    for (int i = 0; i < (int)meta.columns.size(); i++) {
        const Value& v = row[i];
        if (v.isNull) {
            buf.push_back(1);
            continue;
        }
        buf.push_back(0);

        DataType t = meta.columns[i].type;
        if (t == TYPE_INT) {
            const char* p = (const char*)&v.i;
            buf.insert(buf.end(), p, p + 8);
        } else if (t == TYPE_FLOAT) {
            const char* p = (const char*)&v.f;
            buf.insert(buf.end(), p, p + 8);
        } else {
            unsigned short len = v.s.size();
            const char* p = (const char*)&len;
            buf.insert(buf.end(), p, p + 2);
            buf.insert(buf.end(), v.s.begin(), v.s.end());
        }
    }
    return buf;
}

Row Table::decodeRow(const vector<char>& bytes)
{
    Row row;
    int pos = 0;
    for (int i = 0; i < (int)meta.columns.size(); i++) {
        DataType t = meta.columns[i].type;
        bool isNull = bytes[pos];
        pos++;
        if (isNull) {
            row.push_back(makeNull(t));
            continue;
        }

        if (t == TYPE_INT) {
            long long x;
            memcpy(&x, &bytes[pos], 8);
            pos += 8;
            row.push_back(makeInt(x));
        } else if (t == TYPE_FLOAT) {
            double x;
            memcpy(&x, &bytes[pos], 8);
            pos += 8;
            row.push_back(makeFloat(x));
        } else {
            unsigned short len;
            memcpy(&len, &bytes[pos], 2);
            pos += 2;
            string s(bytes.begin() + pos, bytes.begin() + pos + len);
            pos += len;
            row.push_back(makeString(s, t));
        }
    }
    return row;
}

// ---------------- 行操作 ----------------

RID Table::insertRow(const Row& row)
{
    RID rid = data->insert(encodeRow(row));
    for (int i = 0; i < (int)trees.size(); i++) {
        Key key;
        if (makeKey(i, row, key)) {
            trees[i]->insert(key, rid);
        }
    }
    return rid;
}

void Table::deleteRow(RID rid, const Row& row)
{
    for (int i = 0; i < (int)trees.size(); i++) {
        Key key;
        if (makeKey(i, row, key)) {
            trees[i]->erase(key, rid);
        }
    }
    data->erase(rid);
}

RID Table::updateRow(RID rid, const Row& oldRow, const Row& newRow)
{
    // 简单做法：先删掉旧值的索引项，改完记录后再按新值插回去
    // （记录变长放不下时 RID 会变，所以插回去要用新的 RID）
    for (int i = 0; i < (int)trees.size(); i++) {
        Key key;
        if (makeKey(i, oldRow, key)) {
            trees[i]->erase(key, rid);
        }
    }

    RID newRid = data->update(rid, encodeRow(newRow));

    for (int i = 0; i < (int)trees.size(); i++) {
        Key key;
        if (makeKey(i, newRow, key)) {
            trees[i]->insert(key, newRid);
        }
    }
    return newRid;
}

bool Table::getRow(RID rid, Row& row)
{
    vector<char> bytes;
    if (!data->get(rid, bytes)) {
        return false;
    }
    row = decodeRow(bytes);
    return true;
}

void Table::appendRowNoIndex(const Row& row)
{
    data->insert(encodeRow(row));
}

int Table::pageCount()
{
    return data->pageCount();
}

void Table::readPage(int pageId, vector<RID>& rids, vector<Row>& rows)
{
    vector<vector<char>> recs;
    data->readAll(pageId, rids, recs);
    rows.clear();
    for (int i = 0; i < (int)recs.size(); i++) {
        rows.push_back(decodeRow(recs[i]));
    }
}

// ---------------- 索引 ----------------

bool Table::makeKey(int indexNo, const Row& row, Key& key)
{
    const vector<int>& pos = keyPos[indexNo];
    key.n = pos.size();
    for (int j = 0; j < (int)pos.size(); j++) {
        const Value& v = row[pos[j]];
        if (v.isNull) {
            return false;   // NULL 不进索引
        }
        key.v[j] = v.i;
    }
    return true;
}

vector<RID> Table::lookup(int indexNo, const Key& key)
{
    return trees[indexNo]->findEqual(key);
}

vector<RID> Table::lookupRange(int indexNo, long long low, long long high)
{
    return trees[indexNo]->findRange(low, high);
}

int Table::primaryIndex()
{
    for (int i = 0; i < (int)meta.indexes.size(); i++) {
        if (meta.indexes[i].kind == INDEX_PRIMARY) {
            return i;
        }
    }
    return -1;
}

// 扫一遍全表，把 (键, RID) 收集起来，交给 B+ 树批量建树
void Table::buildIndexFile(const IndexMeta& idx)
{
    vector<int> pos;
    for (int j = 0; j < (int)idx.columns.size(); j++) {
        pos.push_back(meta.findColumn(idx.columns[j]));
    }

    // 先数出有多少行，一次把空间分配好。
    // 不然 vector 边加边扩容，扩容时新旧两块内存同时存在，大表会超过 256MB 的内存限制。
    vector<IndexEntry> entries;
    entries.reserve(data->recordCount());

    vector<RID> rids;
    vector<Row> rows;
    for (int p = 0; p < pageCount(); p++) {
        readPage(p, rids, rows);
        for (int r = 0; r < (int)rows.size(); r++) {
            IndexEntry e;
            e.key.n = pos.size();
            e.rid = rids[r];
            bool hasNull = false;
            for (int j = 0; j < (int)pos.size(); j++) {
                if (rows[r][pos[j]].isNull) {
                    hasNull = true;
                    break;
                }
                e.key.v[j] = rows[r][pos[j]].i;
            }
            if (!hasNull) {
                entries.push_back(e);
            }
        }
    }
    BPlusTree::build(indexPath(idx.name), idx.columns.size(), entries);
}

void Table::addIndex(const IndexMeta& idx)
{
    if (idx.columns.empty() || (int)idx.columns.size() > MAX_KEY_COLS) {
        throw runtime_error("an index can have 1 to " + to_string(MAX_KEY_COLS) + " columns");
    }
    for (int j = 0; j < (int)idx.columns.size(); j++) {
        int c = meta.findColumn(idx.columns[j]);
        if (c == -1) {
            throw runtime_error("Unknown column '" + idx.columns[j] + "' in table '" + meta.name + "'");
        }
        if (meta.columns[c].type != TYPE_INT) {
            throw runtime_error("Index can only be built on INT columns, but '" + idx.columns[j] + "' is not INT");
        }
    }

    closeIndexes();
    buildIndexFile(idx);
    meta.indexes.push_back(idx);
    openIndexes();
}

void Table::dropIndex(const string& name)
{
    int i = meta.findIndex(name);
    if (i == -1) {
        return;
    }
    closeIndexes();
    remove(indexPath(meta.indexes[i].name).c_str());
    meta.indexes.erase(meta.indexes.begin() + i);
    openIndexes();
}

void Table::rebuildAllIndexes()
{
    closeIndexes();
    for (int i = 0; i < (int)meta.indexes.size(); i++) {
        buildIndexFile(meta.indexes[i]);
    }
    openIndexes();
}

void Table::removeFiles()
{
    closeIndexes();
    delete data;
    data = nullptr;

    remove(dataPath().c_str());
    for (int i = 0; i < (int)meta.indexes.size(); i++) {
        remove(indexPath(meta.indexes[i].name).c_str());
    }
}
