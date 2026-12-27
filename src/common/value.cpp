#include "common/value.h"

#include <cctype>
#include <cstdio>
#include <stdexcept>

using namespace std;

Value makeNull(DataType t)
{
    Value v;
    v.type = t;
    v.isNull = true;
    return v;
}

Value makeInt(long long x)
{
    Value v;
    v.type = TYPE_INT;
    v.isNull = false;
    v.i = x;
    return v;
}

Value makeFloat(double x)
{
    Value v;
    v.type = TYPE_FLOAT;
    v.isNull = false;
    v.f = x;
    return v;
}

Value makeString(const string& x, DataType t)
{
    Value v;
    v.type = t;
    v.isNull = false;
    v.s = x;
    return v;
}

bool sameRID(const RID& a, const RID& b)
{
    return a.page == b.page && a.slot == b.slot;
}

QueryResult affectedRows(long long n)
{
    QueryResult r;
    r.header.push_back("rows");
    r.rows.push_back(Row{makeInt(n)});
    return r;
}

string toLower(string s)
{
    for (int i = 0; i < (int)s.size(); i++) {
        s[i] = tolower((unsigned char)s[i]);
    }
    return s;
}

string toUpper(string s)
{
    for (int i = 0; i < (int)s.size(); i++) {
        s[i] = toupper((unsigned char)s[i]);
    }
    return s;
}

string trim(const string& s)
{
    int a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) {
        a++;
    }
    while (b > a && isspace((unsigned char)s[b - 1])) {
        b--;
    }
    return s.substr(a, b - a);
}

bool sameName(const string& a, const string& b)
{
    return toLower(a) == toLower(b);
}

string typeName(DataType t, int size)
{
    if (t == TYPE_INT) {
        return "INT";
    }
    if (t == TYPE_FLOAT) {
        return "FLOAT";
    }
    if (t == TYPE_DATE) {
        return "DATE";
    }
    return "VARCHAR(" + to_string(size) + ")";
}

string valueToString(const Value& v)
{
    if (v.isNull) {
        return "NULL";
    }
    if (v.type == TYPE_INT) {
        return to_string(v.i);
    }
    if (v.type == TYPE_FLOAT) {
        // 浮点数统一保留两位小数
        char buf[64];
        snprintf(buf, sizeof(buf), "%.2f", v.f);
        return buf;
    }
    return v.s;
}

// 比较两个值：a<b 返回 -1，相等 0，a>b 返回 1
// NULL 比所有值都小（只在排序时用得到，条件判断前会先排除 NULL）
int compareValue(const Value& a, const Value& b)
{
    if (a.isNull || b.isNull) {
        if (a.isNull && b.isNull) return 0;
        return a.isNull ? -1 : 1;
    }

    bool aNum = (a.type == TYPE_INT || a.type == TYPE_FLOAT);
    bool bNum = (b.type == TYPE_INT || b.type == TYPE_FLOAT);
    if (aNum != bNum) {
        throw runtime_error("Type mismatch: cannot compare number with string");
    }

    if (a.type == TYPE_INT && b.type == TYPE_INT) {
        if (a.i < b.i) return -1;
        if (a.i > b.i) return 1;
        return 0;
    }
    if (aNum) {
        // 一个 INT 一个 FLOAT，都转成 double 比
        double x = (a.type == TYPE_INT) ? a.i : a.f;
        double y = (b.type == TYPE_INT) ? b.i : b.f;
        if (x < y) return -1;
        if (x > y) return 1;
        return 0;
    }

    if (a.s < b.s) return -1;
    if (a.s > b.s) return 1;
    return 0;
}

bool sameValue(const Value& a, const Value& b)
{
    if (a.isNull || b.isNull) {
        return a.isNull && b.isNull;
    }
    return compareValue(a, b) == 0;
}

bool isValidDate(const string& s)
{
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') {
        return false;
    }
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) continue;
        if (!isdigit((unsigned char)s[i])) {
            return false;
        }
    }

    int year = stoi(s.substr(0, 4));
    int month = stoi(s.substr(5, 2));
    int day = stoi(s.substr(8, 2));
    if (month < 1 || month > 12) {
        return false;
    }

    int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (leap) {
        days[1] = 29;
    }
    return day >= 1 && day <= days[month - 1];
}
