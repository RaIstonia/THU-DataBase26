#pragma once

#include "common/value.h"
#include "fs/page_file.h"

#include <string>
#include <vector>

// 记录文件：一张表的数据存在一个 .dat 文件里。
// 每一页是一个"槽页"（slotted page），可以放长度不一样的记录（变长 VARCHAR）：
//
//   | 槽数 | 空闲区结尾 | 槽0 | 槽1 | ... |    空闲    | ... 记录1 | 记录0 |
//     2字节    2字节     每个槽4字节(偏移+长度)            记录从页尾往前放
//
// 槽的长度为 0 表示这个槽是空的（记录被删了）。
// 记录在这一层只是一串字节，不关心里面是什么列。
class RecordFile {
public:
    RecordFile(const std::string& path);
    ~RecordFile();

    static void create(const std::string& path);

    RID insert(const std::vector<char>& rec);
    bool get(RID rid, std::vector<char>& rec);
    void erase(RID rid);
    RID update(RID rid, const std::vector<char>& rec);   // 放不下时会换位置，返回新位置

    int pageCount();
    long long recordCount();   // 一共有多少条记录
    // 读出某一页上所有的记录（全表扫描时一页一页地读）
    void readAll(int pageId, std::vector<RID>& rids, std::vector<std::vector<char>>& recs);

private:
    PageFile* file;
    char page[PAGE_SIZE];

    int insertIntoPage(const std::vector<char>& rec);   // 往 page 里塞，放不下返回 -1
};
