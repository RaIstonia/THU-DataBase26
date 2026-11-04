#pragma once
#include "common.hpp"

namespace tinydb {

class BPlusTree {
public:
    struct Entry { std::vector<int64_t> key; RID rid; };
    static bool create(const std::filesystem::path& path, uint32_t key_count);
    static bool bulkBuild(const std::filesystem::path& path, uint32_t key_count, std::vector<Entry> entries);
    static bool bulkBuildFlat(const std::filesystem::path& path, uint32_t key_count,
                              const std::vector<int64_t>& keys, const std::vector<uint32_t>& pages,
                              const std::vector<uint16_t>& slots);
    BPlusTree(std::filesystem::path path, uint32_t key_count);
    void insert(const std::vector<int64_t>& key, RID rid);
    std::vector<RID> findEqual(const std::vector<int64_t>& key) const;
    std::vector<RID> findRange(int64_t low, bool low_inc, int64_t high, bool high_inc) const;
private:
    struct Node {
        bool leaf=true;
        uint32_t next=std::numeric_limits<uint32_t>::max();
        std::vector<std::vector<int64_t>> keys;
        std::vector<RID> rids;
        std::vector<uint32_t> children;
    };
    struct Header {
        uint32_t magic = 0x54444249;
        uint32_t version = 1;
        uint32_t root = 0;
        uint32_t pages = 1;
        uint32_t key_count = 1;
        uint32_t reserved[11]{};
    };
    static const uint32_t PAGE = 4096;
    static const uint32_t HDR = 64;
    static const uint32_t NONE = 0xffffffffu;
    std::filesystem::path path_;
    uint32_t kc_;
    Header readHeader() const;
    void writeHeader(const Header& h) const;
    Node readNode(uint32_t id) const;
    void writeNode(uint32_t id,const Node& n) const;
    uint32_t alloc(Node n);
    int cmp(const std::vector<int64_t>& a,const std::vector<int64_t>& b) const;
    size_t maxLeaf() const;
    size_t maxInternal() const;
    uint32_t leafFor(const std::vector<int64_t>& key,std::vector<uint32_t>* path,bool upper) const;
    void insertParent(uint32_t left,const std::vector<int64_t>& sep,uint32_t right,std::vector<uint32_t> path);
};

}
