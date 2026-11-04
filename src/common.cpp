#include "common.hpp"
#include <cmath>

namespace tinydb {

std::string lower(std::string s)
{
    for (size_t i = 0; i < s.size(); i++) {
        s[i] = (char)std::tolower((unsigned char)s[i]);
    }
    return s;
}

std::string upper(std::string s)
{
    for (size_t i = 0; i < s.size(); i++) {
        s[i] = (char)std::toupper((unsigned char)s[i]);
    }
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}

std::string typeName(const Column& c)
{
    if (c.type == DataType::Int) return "INT";
    if (c.type == DataType::Float) return "FLOAT";
    if (c.type == DataType::Date) return "DATE";
    return "VARCHAR(" + std::to_string(c.size) + ")";
}

std::string valueText(const Value& v)
{
    if (v.is_null) return "NULL";
    if (v.type == DataType::Int) return std::to_string(v.i);
    if (v.type == DataType::Float) {
        std::ostringstream os;
        os << std::fixed << std::setprecision(2) << v.f;
        return os.str();
    }
    return v.s;
}

bool sameValue(const Value& a, const Value& b)
{
    if (a.is_null || b.is_null) return a.is_null && b.is_null;
    if (a.type != b.type) return false;
    if (a.type == DataType::Int) return a.i == b.i;
    if (a.type == DataType::Float) return a.f == b.f;
    return a.s == b.s;
}

int compareValue(const Value& a, const Value& b)
{
    if (a.is_null && b.is_null) return 0;
    if (a.is_null) return -1;
    if (b.is_null) return 1;
    if (a.type != b.type) throw std::runtime_error("type mismatch");
    if (a.type == DataType::Int) {
        if (a.i < b.i) return -1;
        if (a.i > b.i) return 1;
        return 0;
    }
    if (a.type == DataType::Float) {
        if (a.f < b.f) return -1;
        if (a.f > b.f) return 1;
        return 0;
    }
    if (a.s < b.s) return -1;
    if (a.s > b.s) return 1;
    return 0;
}

static bool leap(int y)
{
    return y % 400 == 0 || (y % 4 == 0 && y % 100 != 0);
}

bool validDate(const std::string& s)
{
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (int i = 0; i < 10; i++) {
        if (i != 4 && i != 7 && !std::isdigit((unsigned char)s[i])) return false;
    }
    int y = std::stoi(s.substr(0, 4));
    int m = std::stoi(s.substr(5, 2));
    int d = std::stoi(s.substr(8, 2));
    if (m < 1 || m > 12) return false;
    int md[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && leap(y)) md[1] = 29;
    return d >= 1 && d <= md[m - 1];
}

int columnIndex(const TableMeta& m, const std::string& name)
{
    std::string n = lower(name);
    for (size_t i = 0; i < m.columns.size(); i++) {
        if (lower(m.columns[i].name) == n) return (int)i;
    }
    return -1;
}

void writeString(std::ostream& os, const std::string& s)
{
    uint32_t n = (uint32_t)s.size();
    os.write((char*)&n, 4);
    os.write(s.data(), n);
}

bool readString(std::istream& is, std::string& s)
{
    uint32_t n = 0;
    if (!is.read((char*)&n, 4)) return false;
    s.resize(n);
    return (bool)is.read(s.data(), n);
}

void writeValue(std::ostream& os, const Value& v)
{
    uint8_t t = (uint8_t)v.type;
    uint8_t n = 0;
    if (v.is_null) n = 1;
    os.write((char*)&t, 1);
    os.write((char*)&n, 1);
    if (v.is_null) return;
    if (v.type == DataType::Int) os.write((char*)&v.i, 8);
    else if (v.type == DataType::Float) os.write((char*)&v.f, 8);
    else writeString(os, v.s);
}

bool readValue(std::istream& is, Value& v)
{
    uint8_t t, n;
    if (!is.read((char*)&t, 1) || !is.read((char*)&n, 1)) return false;
    v.type = (DataType)t;
    v.is_null = n;
    if (v.is_null) return true;
    if (v.type == DataType::Int) return (bool)is.read((char*)&v.i, 8);
    if (v.type == DataType::Float) return (bool)is.read((char*)&v.f, 8);
    return readString(is, v.s);
}

bool saveMeta(const std::filesystem::path& p, const TableMeta& m)
{
    std::ofstream os(p, std::ios::binary | std::ios::trunc);
    if (!os) return false;
    uint32_t magic = 0x5444424d;
    uint32_t ver = 2;
    os.write((char*)&magic, 4);
    os.write((char*)&ver, 4);
    writeString(os, m.name);

    uint32_t n = (uint32_t)m.columns.size();
    os.write((char*)&n, 4);
    for (size_t i = 0; i < m.columns.size(); i++) {
        const Column& c = m.columns[i];
        writeString(os, c.name);
        uint8_t t = (uint8_t)c.type;
        uint8_t nu = c.nullable;
        uint8_t hd = c.has_default;
        os.write((char*)&t, 1);
        os.write((char*)&c.size, 4);
        os.write((char*)&nu, 1);
        os.write((char*)&hd, 1);
        if (c.has_default) writeValue(os, c.default_value);
    }

    n = (uint32_t)m.primary_key.size();
    os.write((char*)&n, 4);
    for (size_t i = 0; i < m.primary_key.size(); i++) writeString(os, m.primary_key[i]);
    writeString(os, m.primary_name);

    n = (uint32_t)m.foreign_keys.size();
    os.write((char*)&n, 4);
    for (size_t i = 0; i < m.foreign_keys.size(); i++) {
        const ForeignKey& f = m.foreign_keys[i];
        writeString(os, f.name);
        uint32_t k = (uint32_t)f.columns.size();
        os.write((char*)&k, 4);
        for (size_t j = 0; j < f.columns.size(); j++) writeString(os, f.columns[j]);
        writeString(os, f.ref_table);
        k = (uint32_t)f.ref_columns.size();
        os.write((char*)&k, 4);
        for (size_t j = 0; j < f.ref_columns.size(); j++) writeString(os, f.ref_columns[j]);
        uint8_t a = f.on_delete_cascade;
        uint8_t b = f.on_update_cascade;
        os.write((char*)&a, 1);
        os.write((char*)&b, 1);
    }

    n = (uint32_t)m.indexes.size();
    os.write((char*)&n, 4);
    for (size_t i = 0; i < m.indexes.size(); i++) {
        const IndexMeta& x = m.indexes[i];
        writeString(os, x.name);
        uint32_t k = (uint32_t)x.columns.size();
        os.write((char*)&k, 4);
        for (size_t j = 0; j < x.columns.size(); j++) writeString(os, x.columns[j]);
        uint8_t e = x.explicit_index;
        uint8_t u = x.unique;
        os.write((char*)&e, 1);
        os.write((char*)&u, 1);
        writeString(os, x.owner);
    }
    return (bool)os;
}

bool loadMeta(const std::filesystem::path& p, TableMeta& m)
{
    std::ifstream is(p, std::ios::binary);
    if (!is) return false;
    uint32_t magic = 0;
    uint32_t ver = 0;
    is.read((char*)&magic, 4);
    is.read((char*)&ver, 4);
    if (magic != 0x5444424d) return false;
    if (!readString(is, m.name)) return false;

    uint32_t n = 0;
    is.read((char*)&n, 4);
    m.columns.clear();
    for (uint32_t i = 0; i < n; i++) {
        Column c;
        uint8_t t, nu, hd;
        if (!readString(is, c.name)) return false;
        is.read((char*)&t, 1);
        is.read((char*)&c.size, 4);
        is.read((char*)&nu, 1);
        is.read((char*)&hd, 1);
        c.type = (DataType)t;
        c.nullable = nu;
        c.has_default = hd;
        if (c.has_default && !readValue(is, c.default_value)) return false;
        m.columns.push_back(c);
    }

    is.read((char*)&n, 4);
    m.primary_key.resize(n);
    for (size_t i = 0; i < m.primary_key.size(); i++) {
        if (!readString(is, m.primary_key[i])) return false;
    }
    if (!readString(is, m.primary_name)) return false;

    is.read((char*)&n, 4);
    m.foreign_keys.clear();
    for (uint32_t i = 0; i < n; i++) {
        ForeignKey f;
        if (!readString(is, f.name)) return false;
        uint32_t k;
        is.read((char*)&k, 4);
        f.columns.resize(k);
        for (size_t j = 0; j < f.columns.size(); j++) readString(is, f.columns[j]);
        readString(is, f.ref_table);
        is.read((char*)&k, 4);
        f.ref_columns.resize(k);
        for (size_t j = 0; j < f.ref_columns.size(); j++) readString(is, f.ref_columns[j]);
        uint8_t a, b;
        is.read((char*)&a, 1);
        is.read((char*)&b, 1);
        f.on_delete_cascade = a;
        f.on_update_cascade = b;
        m.foreign_keys.push_back(f);
    }

    is.read((char*)&n, 4);
    m.indexes.clear();
    for (uint32_t i = 0; i < n; i++) {
        IndexMeta x;
        readString(is, x.name);
        uint32_t k;
        is.read((char*)&k, 4);
        x.columns.resize(k);
        for (size_t j = 0; j < x.columns.size(); j++) readString(is, x.columns[j]);
        uint8_t e, u;
        is.read((char*)&e, 1);
        is.read((char*)&u, 1);
        x.explicit_index = e;
        x.unique = u;
        readString(is, x.owner);
        m.indexes.push_back(x);
    }
    return (bool)is;
}

static void put16(std::vector<char>& b, uint16_t x)
{
    size_t p = b.size();
    b.resize(p + 2);
    std::memcpy(b.data() + p, &x, 2);
}

static void put64(std::vector<char>& b, const void* x)
{
    size_t p = b.size();
    b.resize(p + 8);
    std::memcpy(b.data() + p, x, 8);
}

std::vector<char> encodeRow(const TableMeta& m, const std::vector<Value>& row)
{
    std::vector<char> b;
    b.reserve(64);
    put16(b, (uint16_t)row.size());
    for (size_t i = 0; i < row.size(); i++) {
        uint8_t z = 0;
        if (row[i].is_null) z = 1;
        b.push_back((char)z);
        if (z) continue;
        DataType t = m.columns[i].type;
        if (t == DataType::Int) {
            put64(b, &row[i].i);
        } else if (t == DataType::Float) {
            put64(b, &row[i].f);
        } else {
            put16(b, (uint16_t)row[i].s.size());
            b.insert(b.end(), row[i].s.begin(), row[i].s.end());
        }
    }
    return b;
}

bool decodeRow(const TableMeta& m, const char* data, size_t len, std::vector<Value>& row)
{
    if (len < 2) return false;
    uint16_t n;
    std::memcpy(&n, data, 2);
    size_t p = 2;
    if (n != m.columns.size()) return false;
    row.clear();
    row.reserve(n);
    for (uint16_t i = 0; i < n; i++) {
        if (p >= len) return false;
        bool z = data[p++];
        DataType t = m.columns[i].type;
        Value v = Value::null(t);
        if (!z) {
            v.is_null = false;
            if (t == DataType::Int) {
                if (p + 8 > len) return false;
                std::memcpy(&v.i, data + p, 8);
                p += 8;
            } else if (t == DataType::Float) {
                if (p + 8 > len) return false;
                std::memcpy(&v.f, data + p, 8);
                p += 8;
            } else {
                if (p + 2 > len) return false;
                uint16_t l;
                std::memcpy(&l, data + p, 2);
                p += 2;
                if (p + l > len) return false;
                v.s.assign(data + p, data + p + l);
                p += l;
            }
        }
        row.push_back(v);
    }
    return true;
}

std::vector<int64_t> indexKey(const TableMeta& m, const IndexMeta& idx, const std::vector<Value>& row, bool& has_null)
{
    std::vector<int64_t> k;
    has_null = false;
    k.reserve(idx.columns.size());
    for (size_t i = 0; i < idx.columns.size(); i++) {
        int j = columnIndex(m, idx.columns[i]);
        if (j < 0) {
            has_null = true;
            return {};
        }
        if (row[j].is_null) {
            has_null = true;
            return {};
        }
        if (row[j].type != DataType::Int) {
            has_null = true;
            return {};
        }
        k.push_back(row[j].i);
    }
    return k;
}

}
