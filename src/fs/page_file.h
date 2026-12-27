#pragma once

#include <fstream>
#include <string>

// 所有文件都按 8KB 一页来读写
const int PAGE_SIZE = 8192;

// 页式文件：最底层，只有它直接碰磁盘。
// 构造时把文件打开，之后一直用同一个文件句柄，析构时关闭。
// 上面的记录文件和 B+ 树都只说"读第几页 / 写第几页"。
class PageFile {
public:
    PageFile(const std::string& path);
    ~PageFile();

    static void create(const std::string& path);   // 新建一个空文件（0 页）

    int pageCount() const;
    void readPage(int id, char* buf);
    void writePage(int id, const char* buf);
    int appendPage(const char* buf);   // 在末尾加一页，返回新页的页号

private:
    std::fstream file;
    std::string path;
    int pages;
};
