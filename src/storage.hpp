#pragma once
#include "common.hpp"

namespace tinydb {

// 按记录顺序读表，一次只拿出一行，避免把整张表装进内存。
class RowCursor {
public:
    RowCursor(const std::filesystem::path& path);
    bool next(RID& rid, std::vector<char>& rec);

private:
    std::ifstream in_;
    uint32_t pages_;
    uint32_t page_id_;
    uint16_t slot_id_;
    uint16_t slot_count_;
    std::vector<char> page_;
    bool open_ok_;
    bool loadPage(uint32_t id);
};

class TableFile {
public:
    static const uint32_t PAGE_SIZE = 32768;
    static bool create(const std::filesystem::path& p);
    static bool exists(const std::filesystem::path& p);
    TableFile(std::filesystem::path p) { path_ = p; }

    RID insert(const std::vector<char>& rec);
    bool get(RID rid, std::vector<char>& rec) const;
    bool erase(RID rid);
    RID update(RID rid, const std::vector<char>& rec);
    uint64_t activeCount() const;

    class Appender {
    public:
        Appender(const std::filesystem::path& p);
        ~Appender();
        RID append(const std::vector<char>& rec);
        void flush();

    private:
        std::filesystem::path path_;
        std::fstream f_;
        uint32_t pages_;
        uint32_t cur_;
        std::vector<char> page_;
        bool dirty_;
        void writeHeader();
        void writePage();
    };

private:
    std::filesystem::path path_;
};

}
