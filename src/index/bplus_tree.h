#pragma once

#include "common/value.h"
#include "fs/page_file.h"

#include <string>
#include <vector>

// 索引的键：一列或几列 INT（联合主键/联合外键会用到多列）
const int MAX_KEY_COLS = 4;

struct Key {
    int n = 0;
    long long v[MAX_KEY_COLS];
};

int compareKey(const Key& a, const Key& b);

struct IndexEntry {
    Key key;
    RID rid;
};

// B+ 树索引，存在一个 .idx 文件里。
// 第 0 页是文件头（根节点在哪一页、键有几列），后面每一页是一个节点。
// 叶子节点存 (键, RID)，叶子之间用 next 连成链表，方便往右扫。
// 同一个键可以出现多次（外键、普通索引都会有重复）。
class BPlusTree {
public:
    BPlusTree(const std::string& path);
    ~BPlusTree();

    static void create(const std::string& path, int keyCols);
    // 批量建树：先把所有 (键, RID) 排好序，再从叶子一层一层往上建
    static void build(const std::string& path, int keyCols, std::vector<IndexEntry>& entries);

    void insert(const Key& key, RID rid);
    bool erase(const Key& key, RID rid);
    std::vector<RID> findEqual(const Key& key);
    std::vector<RID> findRange(long long low, long long high);   // 单列索引，闭区间 [low, high]

private:
    struct Node {
        bool leaf = true;
        int next = -1;               // 叶子：右边的叶子
        std::vector<Key> keys;
        std::vector<RID> rids;       // 叶子用
        std::vector<int> children;   // 内部节点用，比 keys 多一个
    };

    PageFile* file;
    int root;
    int keyCols;

    Node readNode(int id);
    void writeNode(int id, const Node& node);
    int newNode(const Node& node);
    void writeHeader();
    int leafMax();
    int innerMax();

    int findLeaf(const Key& key, bool forInsert, std::vector<int>* path, Node& leaf);
    void insertIntoParent(std::vector<int>& path, int left, const Key& sep, int right);

    static void encodeNode(const Node& node, int keyCols, char* buf);
};
