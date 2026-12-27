#include "system/catalog.h"

#include <algorithm>
#include <filesystem>
#include <set>
#include <stdexcept>

using namespace std;
namespace fs = std::filesystem;

static string joinNames(const vector<string>& names)
{
    string s;
    for (int i = 0; i < (int)names.size(); i++) {
        if (i > 0) {
            s += ", ";
        }
        s += names[i];
    }
    return s;
}

Catalog::Catalog(const string& dataDir)
{
    root = dataDir;
    fs::create_directories(root);
}

Catalog::~Catalog()
{
    closeAllTables();
}

string Catalog::dbDir()
{
    return root + "/" + db;
}

string Catalog::metaPath(const string& table)
{
    return dbDir() + "/" + toLower(table) + ".meta";
}

void Catalog::save(Table* t)
{
    saveMeta(metaPath(t->meta.name), t->meta);
}

void Catalog::initAll()
{
    closeAllTables();
    db = "";
    fs::remove_all(root);
    fs::create_directories(root);
}

// ======================= 数据库 =======================

// 按名字找数据库目录（不区分大小写），找不到返回空串
string Catalog::findDatabase(const string& name)
{
    for (auto& entry : fs::directory_iterator(root)) {
        if (entry.is_directory() && sameName(entry.path().filename().string(), name)) {
            return entry.path().filename().string();
        }
    }
    return "";
}

void Catalog::createDatabase(const string& name)
{
    if (findDatabase(name) != "") {
        throw runtime_error("Can't create database '" + name + "'; database exists");
    }
    fs::create_directories(root + "/" + name);
}

void Catalog::dropDatabase(const string& name)
{
    string real = findDatabase(name);
    if (real == "") {
        throw runtime_error("Can't drop database '" + name + "'; database doesn't exist");
    }
    if (real == db) {
        closeAllTables();
        db = "";
    }
    fs::remove_all(root + "/" + real);
}

void Catalog::useDatabase(const string& name)
{
    string real = findDatabase(name);
    if (real == "") {
        throw runtime_error("Unknown database '" + name + "'");
    }
    closeAllTables();
    db = real;
    openAllTables();
}

string Catalog::currentDatabase()
{
    return db;
}

QueryResult Catalog::showDatabases()
{
    vector<string> names;
    for (auto& entry : fs::directory_iterator(root)) {
        if (entry.is_directory()) {
            names.push_back(entry.path().filename().string());
        }
    }
    sort(names.begin(), names.end());

    QueryResult r;
    r.header.push_back("DATABASES");
    for (int i = 0; i < (int)names.size(); i++) {
        r.rows.push_back(Row{makeString(names[i])});
    }
    return r;
}

void Catalog::openAllTables()
{
    for (auto& entry : fs::directory_iterator(dbDir())) {
        if (entry.path().extension() == ".meta") {
            TableMeta m = loadMeta(entry.path().string());
            tables[toLower(m.name)] = new Table(dbDir(), m);
        }
    }
}

void Catalog::closeAllTables()
{
    for (auto it = tables.begin(); it != tables.end(); it++) {
        delete it->second;
    }
    tables.clear();
}

// ======================= 表 =======================

Table* Catalog::getTable(const string& name)
{
    if (db == "") {
        throw runtime_error("No database selected");
    }
    auto it = tables.find(toLower(name));
    if (it == tables.end()) {
        throw runtime_error("Table '" + name + "' doesn't exist");
    }
    return it->second;
}

vector<Table*> Catalog::allTables()
{
    vector<Table*> v;
    for (auto it = tables.begin(); it != tables.end(); it++) {
        v.push_back(it->second);
    }
    return v;
}

// 生成一个没用过的约束/索引名，比如 fk_0、fk_1
string Catalog::newName(const TableMeta& m, const string& prefix)
{
    for (int i = 0; ; i++) {
        string name = prefix + to_string(i);
        if (m.findIndex(name) == -1) {
            return name;
        }
    }
}

// 外键必须引用对方的主键，列数、顺序都要对上，而且都是 INT
void Catalog::checkForeignKey(const TableMeta& child, const ForeignKey& fk, const TableMeta& parent)
{
    if (fk.columns.size() != fk.refColumns.size() || fk.refColumns.size() != parent.primaryKey.size()) {
        throw runtime_error("Foreign key " + fk.name + " must reference the whole primary key of '" + parent.name + "'");
    }
    for (int i = 0; i < (int)fk.columns.size(); i++) {
        if (!sameName(fk.refColumns[i], parent.primaryKey[i])) {
            throw runtime_error("Foreign key " + fk.name + " must reference the primary key of '" + parent.name + "'");
        }
        int c = child.findColumn(fk.columns[i]);
        if (c == -1) {
            throw runtime_error("Unknown column '" + fk.columns[i] + "' in foreign key " + fk.name);
        }
        if (child.columns[c].type != TYPE_INT) {
            throw runtime_error("Foreign key column '" + fk.columns[i] + "' must be INT");
        }
    }
}

void Catalog::createTable(TableMeta meta, vector<IndexMeta> uniques)
{
    if (db == "") {
        throw runtime_error("No database selected");
    }
    if (tables.count(toLower(meta.name))) {
        throw runtime_error("Table '" + meta.name + "' already exists");
    }

    // 列名不能重复；默认值类型要对
    set<string> names;
    for (int i = 0; i < (int)meta.columns.size(); i++) {
        Column& c = meta.columns[i];
        if (!names.insert(toLower(c.name)).second) {
            throw runtime_error("Duplicate column name '" + c.name + "'");
        }
        if (c.hasDefault) {
            castValue(c, c.defaultValue);
        }
    }

    // 主键：列必须是 INT，自动变成 NOT NULL，并建一个主键索引
    if (!meta.primaryKey.empty()) {
        for (int i = 0; i < (int)meta.primaryKey.size(); i++) {
            int c = meta.findColumn(meta.primaryKey[i]);
            if (c == -1) {
                throw runtime_error("Unknown column '" + meta.primaryKey[i] + "' in primary key");
            }
            if (meta.columns[c].type != TYPE_INT) {
                throw runtime_error("Primary key column '" + meta.primaryKey[i] + "' must be INT");
            }
            meta.columns[c].notNull = true;
        }
        IndexMeta idx;
        idx.name = "PRIMARY";
        idx.columns = meta.primaryKey;
        idx.kind = INDEX_PRIMARY;
        meta.indexes.push_back(idx);
    }

    // 外键：检查引用的表，并在外键列上建索引（删父表的行时要用它找子表的行）
    for (int i = 0; i < (int)meta.foreignKeys.size(); i++) {
        ForeignKey& fk = meta.foreignKeys[i];
        if (fk.name == "") {
            fk.name = newName(meta, "fk_");
        }
        if (sameName(fk.refTable, meta.name)) {
            checkForeignKey(meta, fk, meta);   // 引用自己
        } else {
            checkForeignKey(meta, fk, getTable(fk.refTable)->meta);
        }

        IndexMeta idx;
        idx.name = fk.name;
        idx.columns = fk.columns;
        idx.kind = INDEX_FOREIGN;
        meta.indexes.push_back(idx);
    }

    for (int i = 0; i < (int)uniques.size(); i++) {
        if (uniques[i].name == "") {
            uniques[i].name = newName(meta, "uq_");
        }
        meta.indexes.push_back(uniques[i]);
    }

    // 所有索引：名字不重复、列存在、列是 INT
    for (int i = 0; i < (int)meta.indexes.size(); i++) {
        if (meta.findIndex(meta.indexes[i].name) != i) {
            throw runtime_error("Duplicate key name '" + meta.indexes[i].name + "'");
        }
        for (int j = 0; j < (int)meta.indexes[i].columns.size(); j++) {
            int c = meta.findColumn(meta.indexes[i].columns[j]);
            if (c == -1) {
                throw runtime_error("Unknown column '" + meta.indexes[i].columns[j] + "'");
            }
            if (meta.columns[c].type != TYPE_INT) {
                throw runtime_error("Index can only be built on INT columns");
            }
        }
        if ((int)meta.indexes[i].columns.size() > MAX_KEY_COLS) {
            throw runtime_error("Too many columns in one key");
        }
    }

    Table* t = new Table(dbDir(), meta, true);
    tables[toLower(meta.name)] = t;
    save(t);
}

void Catalog::dropTable(const string& name)
{
    Table* t = getTable(name);
    for (Table* other : allTables()) {
        if (other == t) {
            continue;
        }
        for (int i = 0; i < (int)other->meta.foreignKeys.size(); i++) {
            if (sameName(other->meta.foreignKeys[i].refTable, t->meta.name)) {
                throw runtime_error("Cannot drop table '" + t->meta.name + "': table '" + other->meta.name + "' references it");
            }
        }
    }

    string meta = metaPath(t->meta.name);
    t->removeFiles();
    fs::remove(meta);
    tables.erase(toLower(t->meta.name));
    delete t;
}

QueryResult Catalog::showTables()
{
    if (db == "") {
        throw runtime_error("No database selected");
    }
    QueryResult r;
    r.header.push_back("TABLES");
    for (Table* t : allTables()) {
        r.rows.push_back(Row{makeString(t->meta.name)});
    }
    return r;
}

QueryResult Catalog::showIndexes()
{
    if (db == "") {
        throw runtime_error("No database selected");
    }
    QueryResult r;
    r.header = {"TABLE", "INDEX", "COLUMNS", "KIND"};
    const char* kindName[] = {"PRIMARY", "FOREIGN", "UNIQUE", "INDEX"};
    for (Table* t : allTables()) {
        for (int i = 0; i < (int)t->meta.indexes.size(); i++) {
            const IndexMeta& idx = t->meta.indexes[i];
            string cols;
            for (int j = 0; j < (int)idx.columns.size(); j++) {
                if (j > 0) cols += " ";
                cols += idx.columns[j];
            }
            Row row;
            row.push_back(makeString(t->meta.name));
            row.push_back(makeString(idx.name));
            row.push_back(makeString(cols));
            row.push_back(makeString(kindName[idx.kind]));
            r.rows.push_back(row);
        }
    }
    return r;
}

QueryResult Catalog::describe(const string& name)
{
    Table* t = getTable(name);
    const TableMeta& m = t->meta;

    QueryResult r;
    r.header = {"Field", "Type", "Null", "Default"};
    for (int i = 0; i < (int)m.columns.size(); i++) {
        const Column& c = m.columns[i];
        Row row;
        row.push_back(makeString(c.name));
        row.push_back(makeString(typeName(c.type, c.size)));
        row.push_back(makeString(c.notNull ? "NO" : "YES"));
        if (c.hasDefault) {
            row.push_back(makeString(valueToString(c.defaultValue)));
        } else {
            row.push_back(makeString("NULL"));
        }
        r.rows.push_back(row);
    }

    // 表格下面再列出约束，格式是评测要求的
    if (!m.primaryKey.empty()) {
        r.tail.push_back("PRIMARY KEY " + m.primaryName + "(" + joinNames(m.primaryKey) + ");");
    }
    for (int i = 0; i < (int)m.foreignKeys.size(); i++) {
        const ForeignKey& fk = m.foreignKeys[i];
        r.tail.push_back("FOREIGN KEY " + fk.name + "(" + joinNames(fk.columns) + ") REFERENCES "
                         + fk.refTable + "(" + joinNames(fk.refColumns) + ");");
    }
    for (int i = 0; i < (int)m.indexes.size(); i++) {
        if (m.indexes[i].kind == INDEX_UNIQUE) {
            r.tail.push_back("UNIQUE (" + joinNames(m.indexes[i].columns) + ");");
        }
    }
    for (int i = 0; i < (int)m.indexes.size(); i++) {
        if (m.indexes[i].kind == INDEX_NORMAL) {
            r.tail.push_back("INDEX (" + joinNames(m.indexes[i].columns) + ");");
        }
    }
    return r;
}

// ======================= ALTER TABLE =======================

// 检查表里已有的数据在这几列上有没有重复（加主键、加 UNIQUE 之前用）
void Catalog::checkNoDuplicate(Table* t, const vector<string>& cols, bool allowNull)
{
    vector<int> pos;
    for (int j = 0; j < (int)cols.size(); j++) {
        int c = t->meta.findColumn(cols[j]);
        if (c == -1) {
            throw runtime_error("Unknown column '" + cols[j] + "' in table '" + t->meta.name + "'");
        }
        pos.push_back(c);
    }

    set<vector<long long>> seen;
    vector<RID> rids;
    vector<Row> rows;
    for (int p = 0; p < t->pageCount(); p++) {
        t->readPage(p, rids, rows);
        for (int r = 0; r < (int)rows.size(); r++) {
            vector<long long> key;
            bool hasNull = false;
            for (int j = 0; j < (int)pos.size(); j++) {
                if (rows[r][pos[j]].isNull) {
                    hasNull = true;
                }
                key.push_back(rows[r][pos[j]].i);
            }
            if (hasNull) {
                if (allowNull) {
                    continue;
                }
                throw runtime_error("Column " + joinNames(cols) + " contains NULL values");
            }
            if (!seen.insert(key).second) {
                throw runtime_error("Duplicate entry in column " + joinNames(cols) + " of table '" + t->meta.name + "'");
            }
        }
    }
}

void Catalog::addIndex(const string& table, string name, const vector<string>& cols)
{
    Table* t = getTable(table);
    if (name == "") {
        name = newName(t->meta, "idx_");
    }
    if (t->meta.findIndex(name) != -1) {
        throw runtime_error("Duplicate key name '" + name + "'");
    }

    IndexMeta idx;
    idx.name = name;
    idx.columns = cols;
    idx.kind = INDEX_NORMAL;
    t->addIndex(idx);
    save(t);
}

void Catalog::dropIndex(const string& table, const string& name)
{
    Table* t = getTable(table);
    int i = t->meta.findIndex(name);
    // 主键、外键自带的索引不能用 DROP INDEX 删
    if (i == -1 || t->meta.indexes[i].kind == INDEX_PRIMARY || t->meta.indexes[i].kind == INDEX_FOREIGN) {
        throw runtime_error("Can't DROP INDEX '" + name + "'; check that it exists");
    }
    t->dropIndex(name);
    save(t);
}

void Catalog::addPrimaryKey(const string& table, const string& name, const vector<string>& cols)
{
    Table* t = getTable(table);
    if (!t->meta.primaryKey.empty()) {
        throw runtime_error("Multiple primary key defined");
    }
    checkNoDuplicate(t, cols, false);

    IndexMeta idx;
    idx.name = "PRIMARY";
    idx.columns = cols;
    idx.kind = INDEX_PRIMARY;
    t->addIndex(idx);   // 列不存在或不是 INT 会在这里报错

    for (int i = 0; i < (int)cols.size(); i++) {
        t->meta.columns[t->meta.findColumn(cols[i])].notNull = true;
    }
    t->meta.primaryKey = cols;
    t->meta.primaryName = name;
    save(t);
}

void Catalog::dropPrimaryKey(const string& table)
{
    Table* t = getTable(table);
    if (t->meta.primaryKey.empty()) {
        throw runtime_error("Can't DROP 'PRIMARY'; check that the primary key exists");
    }
    for (Table* other : allTables()) {
        for (int i = 0; i < (int)other->meta.foreignKeys.size(); i++) {
            if (sameName(other->meta.foreignKeys[i].refTable, t->meta.name)) {
                throw runtime_error("Cannot drop the primary key of '" + t->meta.name + "': table '"
                                    + other->meta.name + "' references it");
            }
        }
    }

    t->dropIndex("PRIMARY");
    t->meta.primaryKey.clear();
    t->meta.primaryName = "";
    save(t);
}

void Catalog::addForeignKey(const string& table, ForeignKey fk)
{
    Table* t = getTable(table);
    if (fk.name == "") {
        fk.name = newName(t->meta, "fk_");
    }
    if (t->meta.findIndex(fk.name) != -1) {
        throw runtime_error("Duplicate foreign key name '" + fk.name + "'");
    }

    Table* parent = getTable(fk.refTable);
    checkForeignKey(t->meta, fk, parent->meta);

    // 已有的每一行都要能在父表里找到对应的主键
    vector<int> pos;
    for (int j = 0; j < (int)fk.columns.size(); j++) {
        pos.push_back(t->meta.findColumn(fk.columns[j]));
    }
    int pk = parent->primaryIndex();
    vector<RID> rids;
    vector<Row> rows;
    for (int p = 0; p < t->pageCount(); p++) {
        t->readPage(p, rids, rows);
        for (int r = 0; r < (int)rows.size(); r++) {
            Key key;
            key.n = pos.size();
            bool hasNull = false;
            for (int j = 0; j < (int)pos.size(); j++) {
                if (rows[r][pos[j]].isNull) {
                    hasNull = true;
                }
                key.v[j] = rows[r][pos[j]].i;
            }
            if (!hasNull && parent->lookup(pk, key).empty()) {
                throw runtime_error("Cannot add foreign key " + fk.name + ": some rows have no matching row in '"
                                    + parent->meta.name + "'");
            }
        }
    }

    IndexMeta idx;
    idx.name = fk.name;
    idx.columns = fk.columns;
    idx.kind = INDEX_FOREIGN;
    t->addIndex(idx);
    t->meta.foreignKeys.push_back(fk);
    save(t);
}

void Catalog::dropForeignKey(const string& table, const string& name)
{
    Table* t = getTable(table);
    vector<ForeignKey>& fks = t->meta.foreignKeys;
    for (int i = 0; i < (int)fks.size(); i++) {
        if (sameName(fks[i].name, name)) {
            t->dropIndex(fks[i].name);
            fks.erase(fks.begin() + i);
            save(t);
            return;
        }
    }
    throw runtime_error("Can't DROP FOREIGN KEY '" + name + "'; check that it exists");
}

void Catalog::addUnique(const string& table, string name, const vector<string>& cols)
{
    Table* t = getTable(table);
    if (name == "") {
        name = newName(t->meta, "uq_");
    }
    if (t->meta.findIndex(name) != -1) {
        throw runtime_error("Duplicate key name '" + name + "'");
    }
    checkNoDuplicate(t, cols, true);

    IndexMeta idx;
    idx.name = name;
    idx.columns = cols;
    idx.kind = INDEX_UNIQUE;
    t->addIndex(idx);
    save(t);
}
