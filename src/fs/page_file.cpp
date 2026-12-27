#include "fs/page_file.h"

#include <stdexcept>

using namespace std;

PageFile::PageFile(const string& p)
{
    path = p;
    file.open(path, ios::in | ios::out | ios::binary);
    if (!file) {
        throw runtime_error("cannot open file " + path);
    }

    // 文件大小 / 页大小 = 页数
    file.seekg(0, ios::end);
    long long size = file.tellg();
    pages = size / PAGE_SIZE;
}

PageFile::~PageFile()
{
    file.close();
}

void PageFile::create(const string& path)
{
    ofstream out(path, ios::binary | ios::trunc);
    if (!out) {
        throw runtime_error("cannot create file " + path);
    }
}

int PageFile::pageCount() const
{
    return pages;
}

void PageFile::readPage(int id, char* buf)
{
    if (id < 0 || id >= pages) {
        throw runtime_error("read page out of range: " + path);
    }
    file.clear();
    file.seekg((long long)id * PAGE_SIZE);
    file.read(buf, PAGE_SIZE);
    if (!file) {
        throw runtime_error("read page failed: " + path);
    }
}

void PageFile::writePage(int id, const char* buf)
{
    if (id < 0 || id > pages) {
        throw runtime_error("write page out of range: " + path);
    }
    file.clear();
    file.seekp((long long)id * PAGE_SIZE);
    file.write(buf, PAGE_SIZE);
    if (!file) {
        throw runtime_error("write page failed: " + path);
    }
    if (id == pages) {
        pages++;
    }
}

int PageFile::appendPage(const char* buf)
{
    int id = pages;
    writePage(id, buf);
    return id;
}
