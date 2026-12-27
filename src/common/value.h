#pragma once

#include <string>
#include <vector>

// 整个程序都会用到的基本类型：数据类型、值、一行、记录位置、查询结果

enum DataType {
    TYPE_INT,
    TYPE_FLOAT,
    TYPE_VARCHAR,
    TYPE_DATE     // 日期按 "yyyy-mm-dd" 字符串存
};

struct Value {
    DataType type = TYPE_INT;
    bool isNull = true;
    long long i = 0;    // INT 用
    double f = 0;       // FLOAT 用
    std::string s;      // VARCHAR / DATE 用
};

Value makeNull(DataType t);
Value makeInt(long long x);
Value makeFloat(double x);
Value makeString(const std::string& x, DataType t = TYPE_VARCHAR);

typedef std::vector<Value> Row;

// 记录在数据文件里的位置：第几页的第几个槽
struct RID {
    int page = 0;
    int slot = 0;
};

bool sameRID(const RID& a, const RID& b);

// 一条语句执行完的输出
struct QueryResult {
    std::vector<std::string> header;
    std::vector<Row> rows;
    std::vector<std::string> tail;   // DESC 最后那几行约束信息
};

QueryResult affectedRows(long long n);

// 一些小工具
std::string toLower(std::string s);
std::string toUpper(std::string s);
std::string trim(const std::string& s);
bool sameName(const std::string& a, const std::string& b);   // 不区分大小写
std::string typeName(DataType t, int size);
std::string valueToString(const Value& v);
int compareValue(const Value& a, const Value& b);
bool sameValue(const Value& a, const Value& b);
bool isValidDate(const std::string& s);
