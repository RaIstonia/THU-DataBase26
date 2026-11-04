#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace tinydb {

enum DataType { Int, Float, Varchar, Date };

struct Value {
    DataType type = DataType::Int;
    bool is_null = true;
    int64_t i = 0;
    double f = 0;
    std::string s;

    static Value null(DataType t)
    {
        Value v;
        v.type = t;
        return v;
    }
    static Value integer(int64_t x)
    {
        Value v;
        v.type = DataType::Int;
        v.is_null = false;
        v.i = x;
        return v;
    }
    static Value floating(double x)
    {
        Value v;
        v.type = DataType::Float;
        v.is_null = false;
        v.f = x;
        return v;
    }
    static Value text(std::string x, DataType t = DataType::Varchar)
    {
        Value v;
        v.type = t;
        v.is_null = false;
        v.s = x;
        return v;
    }
};

struct RID {
    uint32_t page = 0;
    uint16_t slot = 0;
    bool operator==(const RID& o) const { return page==o.page && slot==o.slot; }
};

struct Column {
    std::string name;
    DataType type = DataType::Int;
    uint32_t size = 0;
    bool nullable = true;
    bool has_default = false;
    Value default_value;
};

struct ForeignKey {
    std::string name;
    std::vector<std::string> columns;
    std::string ref_table;
    std::vector<std::string> ref_columns;
    bool on_delete_cascade = false;
    bool on_update_cascade = false;
};

struct IndexMeta {
    std::string name;
    std::vector<std::string> columns;
    bool explicit_index = true;
    bool unique = false;
    std::string owner;
};

struct TableMeta {
    std::string name;
    std::vector<Column> columns;
    std::vector<std::string> primary_key;
    std::string primary_name;
    std::vector<ForeignKey> foreign_keys;
    std::vector<IndexMeta> indexes;
};

struct QueryResult {
    bool error = false;
    std::string error_message;
    std::vector<std::string> header;
    std::vector<std::vector<Value>> rows;
    std::vector<std::string> extra_lines;
};

std::string lower(std::string s);
std::string upper(std::string s);
std::string trim(const std::string& s);
std::string typeName(const Column& c);
std::string valueText(const Value& v);
bool sameValue(const Value& a, const Value& b);
int compareValue(const Value& a, const Value& b);
bool validDate(const std::string& s);
int columnIndex(const TableMeta& m, const std::string& name);

void writeString(std::ostream& os, const std::string& s);
bool readString(std::istream& is, std::string& s);
void writeValue(std::ostream& os, const Value& v);
bool readValue(std::istream& is, Value& v);
bool saveMeta(const std::filesystem::path& p, const TableMeta& m);
bool loadMeta(const std::filesystem::path& p, TableMeta& m);

std::vector<char> encodeRow(const TableMeta& m, const std::vector<Value>& row);
bool decodeRow(const TableMeta& m, const char* data, size_t len, std::vector<Value>& row);
std::vector<int64_t> indexKey(const TableMeta& m, const IndexMeta& idx, const std::vector<Value>& row, bool& has_null);

}
