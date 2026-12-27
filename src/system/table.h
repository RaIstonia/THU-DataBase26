#pragma once

#include "common/value.h"
#include "index/bplus_tree.h"
#include "record/record_file.h"
#include "system/meta.h"

#include <string>
#include <vector>

// 一张打开的表 = 表结构(meta) + 数据文件 + 它的所有索引。
//
// 规矩：上层要插入/删除/修改一行，只能调用这里的函数，
// 这里负责把每个索引都同步好。所以索引里的内容永远和表一致。
class Table {
public:
    TableMeta meta;

    Table(const std::string& dir, const TableMeta& m, bool createFiles = false);
    ~Table();

    // ---- 行操作（都会顺便维护索引）----
    RID insertRow(const Row& row);
    void deleteRow(RID rid, const Row& row);
    RID updateRow(RID rid, const Row& oldRow, const Row& newRow);
    bool getRow(RID rid, Row& row);

    // LOAD 专用：只写数据不碰索引，全部写完后调用 rebuildAllIndexes()
    void appendRowNoIndex(const Row& row);

    // ---- 全表扫描：一页一页地读 ----
    int pageCount();
    void readPage(int pageId, std::vector<RID>& rids, std::vector<Row>& rows);

    // ---- 索引 ----
    void addIndex(const IndexMeta& idx);
    void dropIndex(const std::string& name);
    void rebuildAllIndexes();
    int primaryIndex();       // 主键索引是 meta.indexes 里的第几个，没有返回 -1

    bool makeKey(int indexNo, const Row& row, Key& key);   // 键里有 NULL 就返回 false
    std::vector<RID> lookup(int indexNo, const Key& key);
    std::vector<RID> lookupRange(int indexNo, long long low, long long high);

    // DROP TABLE 用：关掉并删除数据文件和索引文件
    void removeFiles();

private:
    std::string dir;
    RecordFile* data;
    std::vector<BPlusTree*> trees;           // 和 meta.indexes 一一对应
    std::vector<std::vector<int>> keyPos;    // 每个索引用到的是第几列

    std::string dataPath();
    std::string indexPath(const std::string& indexName);
    void openIndexes();
    void closeIndexes();
    void buildIndexFile(const IndexMeta& idx);

    std::vector<char> encodeRow(const Row& row);
    Row decodeRow(const std::vector<char>& bytes);
};
