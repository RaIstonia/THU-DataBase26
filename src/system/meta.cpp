#include "system/meta.h"

#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

using namespace std;

int TableMeta::findColumn(const string& col) const
{
    for (int i = 0; i < (int)columns.size(); i++) {
        if (sameName(columns[i].name, col)) {
            return i;
        }
    }
    return -1;
}

int TableMeta::findIndex(const string& indexName) const
{
    for (int i = 0; i < (int)indexes.size(); i++) {
        if (sameName(indexes[i].name, indexName)) {
            return i;
        }
    }
    return -1;
}

static void typeError(const Column& col)
{
    throw runtime_error("Type mismatch: column '" + col.name + "' is " + typeName(col.type, col.size));
}

void castValue(const Column& col, Value& v)
{
    if (v.isNull) {
        if (col.notNull) {
            throw runtime_error("Column '" + col.name + "' cannot be null");
        }
        v.type = col.type;
        return;
    }

    if (col.type == TYPE_INT) {
        if (v.type != TYPE_INT) {
            typeError(col);
        }
    }
    else if (col.type == TYPE_FLOAT) {
        if (v.type == TYPE_INT) {
            v = makeFloat(v.i);
        } else if (v.type != TYPE_FLOAT) {
            typeError(col);
        }
    }
    else {
        // VARCHAR 和 DATE 都要求给的是字符串
        if (v.type != TYPE_VARCHAR && v.type != TYPE_DATE) {
            typeError(col);
        }
        if (col.type == TYPE_DATE && !isValidDate(v.s)) {
            throw runtime_error("Incorrect date value: '" + v.s + "'");
        }
        if (col.type == TYPE_VARCHAR && (int)v.s.size() > col.size) {
            throw runtime_error("Data too long for column '" + col.name + "'");
        }
        v.type = col.type;
    }
}

// .meta 文件是一个文本文件，一行一个东西，可以直接打开看。
// 名字列表先写个数，再一行一个名字。

static void writeList(ofstream& out, const vector<string>& v)
{
    out << v.size() << "\n";
    for (int i = 0; i < (int)v.size(); i++) {
        out << v[i] << "\n";
    }
}

static string readLine(ifstream& in)
{
    string s;
    if (!getline(in, s)) {
        throw runtime_error("meta file is broken");
    }
    return s;
}

static int readInt(ifstream& in)
{
    return stoi(readLine(in));
}

static vector<string> readList(ifstream& in)
{
    vector<string> v;
    int n = readInt(in);
    for (int i = 0; i < n; i++) {
        v.push_back(readLine(in));
    }
    return v;
}

void saveMeta(const string& path, const TableMeta& m)
{
    ofstream out(path, ios::trunc);
    if (!out) {
        throw runtime_error("cannot write " + path);
    }

    out << m.name << "\n";

    out << m.columns.size() << "\n";
    for (int i = 0; i < (int)m.columns.size(); i++) {
        const Column& c = m.columns[i];
        out << c.name << "\n";
        out << c.type << " " << c.size << " " << c.notNull << " " << c.hasDefault << "\n";
        if (c.hasDefault) {
            // 默认值：先写是不是 NULL，再写值本身
            const Value& v = c.defaultValue;
            out << v.isNull << "\n";
            if (v.type == TYPE_INT) {
                out << v.i << "\n";
            } else if (v.type == TYPE_FLOAT) {
                out << setprecision(17) << v.f << "\n";
            } else {
                out << v.s << "\n";
            }
        }
    }

    writeList(out, m.primaryKey);
    out << m.primaryName << "\n";

    out << m.foreignKeys.size() << "\n";
    for (int i = 0; i < (int)m.foreignKeys.size(); i++) {
        const ForeignKey& fk = m.foreignKeys[i];
        out << fk.name << "\n";
        writeList(out, fk.columns);
        out << fk.refTable << "\n";
        writeList(out, fk.refColumns);
        out << fk.onDeleteCascade << " " << fk.onUpdateCascade << "\n";
    }

    out << m.indexes.size() << "\n";
    for (int i = 0; i < (int)m.indexes.size(); i++) {
        out << m.indexes[i].name << "\n";
        out << m.indexes[i].kind << "\n";
        writeList(out, m.indexes[i].columns);
    }
}

TableMeta loadMeta(const string& path)
{
    ifstream in(path);
    if (!in) {
        throw runtime_error("cannot read " + path);
    }

    TableMeta m;
    m.name = readLine(in);

    int n = readInt(in);
    for (int i = 0; i < n; i++) {
        Column c;
        c.name = readLine(in);
        int type;
        istringstream ss(readLine(in));
        ss >> type >> c.size >> c.notNull >> c.hasDefault;
        c.type = (DataType)type;

        if (c.hasDefault) {
            bool isNull = readInt(in);
            string text = readLine(in);
            if (isNull) {
                c.defaultValue = makeNull(c.type);
            } else if (c.type == TYPE_INT) {
                c.defaultValue = makeInt(stoll(text));
            } else if (c.type == TYPE_FLOAT) {
                c.defaultValue = makeFloat(stod(text));
            } else {
                c.defaultValue = makeString(text, c.type);
            }
        }
        m.columns.push_back(c);
    }

    m.primaryKey = readList(in);
    m.primaryName = readLine(in);

    n = readInt(in);
    for (int i = 0; i < n; i++) {
        ForeignKey fk;
        fk.name = readLine(in);
        fk.columns = readList(in);
        fk.refTable = readLine(in);
        fk.refColumns = readList(in);
        istringstream ss(readLine(in));
        ss >> fk.onDeleteCascade >> fk.onUpdateCascade;
        m.foreignKeys.push_back(fk);
    }

    n = readInt(in);
    for (int i = 0; i < n; i++) {
        IndexMeta idx;
        idx.name = readLine(in);
        idx.kind = (IndexKind)readInt(in);
        idx.columns = readList(in);
        m.indexes.push_back(idx);
    }
    return m;
}
