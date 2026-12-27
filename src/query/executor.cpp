#include "query/executor.h"

#include <fstream>
#include <stdexcept>

using namespace std;

Executor::Executor(Catalog& c) : catalog(c)
{
}

QueryResult Executor::execute(Statement& s)
{
    QueryResult empty;
    switch (s.type) {
    case ST_CREATE_DB:
        catalog.createDatabase(s.name);
        break;
    case ST_DROP_DB:
        catalog.dropDatabase(s.name);
        break;
    case ST_SHOW_DBS:
        return catalog.showDatabases();
    case ST_USE_DB:
        catalog.useDatabase(s.name);
        break;
    case ST_SHOW_TABLES:
        return catalog.showTables();
    case ST_SHOW_INDEXES:
        return catalog.showIndexes();

    case ST_CREATE_TABLE:
        catalog.createTable(s.create, s.uniques);
        break;
    case ST_DROP_TABLE:
        catalog.dropTable(s.name);
        break;
    case ST_DESC:
        return catalog.describe(s.name);

    case ST_ADD_INDEX:
        catalog.addIndex(s.name, s.indexName, s.columns);
        break;
    case ST_DROP_INDEX:
        catalog.dropIndex(s.name, s.indexName);
        break;
    case ST_ADD_PRIMARY:
        catalog.addPrimaryKey(s.name, s.indexName, s.columns);
        break;
    case ST_DROP_PRIMARY:
        catalog.dropPrimaryKey(s.name);
        break;
    case ST_ADD_FOREIGN:
        catalog.addForeignKey(s.name, s.fk);
        break;
    case ST_DROP_FOREIGN:
        catalog.dropForeignKey(s.name, s.indexName);
        break;
    case ST_ADD_UNIQUE:
        catalog.addUnique(s.name, s.indexName, s.columns);
        break;

    case ST_LOAD:
        return loadFile(s.file, s.name);
    case ST_INSERT:
        return insertRows(s);
    case ST_DELETE:
        return deleteRows(s);
    case ST_UPDATE:
        return updateRows(s);
    case ST_EXPLAIN:
        return explain(*s.select);
    case ST_SELECT:
        return runSelect(*s.select);

    case ST_EMPTY:
        break;
    }
    return empty;
}

// ======================= 约束检查 =======================

// 报错时显示键的值，比如 '1-2'（不用逗号，批处理输出是按逗号分列的）
static string keyText(const Key& key)
{
    string s = "'";
    for (int i = 0; i < key.n; i++) {
        if (i > 0) s += "-";
        s += to_string(key.v[i]);
    }
    return s + "'";
}

// 插入或修改一行之前检查：
//   1. 主键 / UNIQUE 不能重复（self 是正在修改的这一行自己，不算重复）
//   2. 外键的值在父表里必须存在
// （类型和 NOT NULL 在 castValue 里已经查过了）
void Executor::checkRow(Table* t, const Row& row, RID* self)
{
    for (int i = 0; i < (int)t->meta.indexes.size(); i++) {
        IndexKind kind = t->meta.indexes[i].kind;
        if (kind != INDEX_PRIMARY && kind != INDEX_UNIQUE) {
            continue;
        }
        Key key;
        if (!t->makeKey(i, row, key)) {
            continue;
        }
        vector<RID> found = t->lookup(i, key);
        for (RID r : found) {
            if (self == nullptr || !sameRID(r, *self)) {
                throw runtime_error("Duplicate entry " + keyText(key) + " in table '" + t->meta.name + "'");
            }
        }
    }

    for (const ForeignKey& fk : t->meta.foreignKeys) {
        Key key;
        key.n = fk.columns.size();
        bool hasNull = false;
        for (int j = 0; j < key.n; j++) {
            const Value& v = row[t->meta.findColumn(fk.columns[j])];
            if (v.isNull) {
                hasNull = true;
            }
            key.v[j] = v.i;
        }
        if (hasNull) {
            continue;   // 外键列是 NULL 就不检查
        }

        Table* parent = catalog.getTable(fk.refTable);
        if (parent->lookup(parent->primaryIndex(), key).empty()) {
            throw runtime_error("Cannot add or update a child row: a foreign key constraint fails ("
                                + fk.name + " " + keyText(key) + ")");
        }
    }
}

// 找出所有引用了 parent 这一行的子表行：用这一行的主键值，去子表的外键索引里查
vector<Executor::ChildRows> Executor::findChildRows(Table* parent, const Row& row)
{
    vector<ChildRows> result;
    for (Table* child : catalog.allTables()) {
        for (const ForeignKey& fk : child->meta.foreignKeys) {
            if (!sameName(fk.refTable, parent->meta.name)) {
                continue;
            }

            Key key;
            key.n = fk.refColumns.size();
            for (int j = 0; j < key.n; j++) {
                key.v[j] = row[parent->meta.findColumn(fk.refColumns[j])].i;
            }

            ChildRows cr;
            cr.child = child;
            cr.fk = fk;
            cr.rids = child->lookup(child->meta.findIndex(fk.name), key);
            if (!cr.rids.empty()) {
                result.push_back(cr);
            }
        }
    }
    return result;
}

// ======================= INSERT =======================

QueryResult Executor::insertRows(Statement& s)
{
    Table* t = catalog.getTable(s.name);
    long long count = 0;
    for (Row row : s.values) {
        if (row.size() != t->meta.columns.size()) {
            throw runtime_error("Column count doesn't match value count");
        }
        for (int i = 0; i < (int)row.size(); i++) {
            castValue(t->meta.columns[i], row[i]);
        }
        checkRow(t, row, nullptr);
        t->insertRow(row);
        count++;
    }
    return affectedRows(count);
}

// ======================= DELETE =======================

void Executor::deleteWithCascade(Table* t, RID rid, const Row& row)
{
    vector<ChildRows> children = findChildRows(t, row);

    // 还有子表的行引用它，而且外键不是 ON DELETE CASCADE，就不能删
    for (const ChildRows& cr : children) {
        for (RID r : cr.rids) {
            bool itself = (cr.child == t && sameRID(r, rid));
            if (!itself && !cr.fk.onDeleteCascade) {
                throw runtime_error("Cannot delete or update a parent row: a foreign key constraint fails ("
                                    + cr.child->meta.name + "." + cr.fk.name + ")");
            }
        }
    }

    t->deleteRow(rid, row);

    // 级联删除：引用它的子表行也一起删
    for (const ChildRows& cr : children) {
        for (RID r : cr.rids) {
            Row childRow;
            if (cr.child->getRow(r, childRow)) {
                deleteWithCascade(cr.child, r, childRow);
            }
        }
    }
}

QueryResult Executor::deleteRows(Statement& s)
{
    Table* t = catalog.getTable(s.name);
    vector<RID> rids = matchRows(t, s.where);

    long long count = 0;
    for (RID rid : rids) {
        Row row;
        if (!t->getRow(rid, row)) {
            continue;   // 已经被级联删掉了
        }
        deleteWithCascade(t, rid, row);
        count++;
    }
    return affectedRows(count);
}

// ======================= UPDATE =======================

QueryResult Executor::updateRows(Statement& s)
{
    Table* t = catalog.getTable(s.name);

    // 先把 SET 后面的列和值准备好
    vector<int> setCols;
    vector<Value> setValues;
    for (auto& p : s.sets) {
        int c = t->meta.findColumn(p.first);
        if (c == -1) {
            throw runtime_error("Unknown column '" + p.first + "' in table '" + t->meta.name + "'");
        }
        Value v = p.second;
        castValue(t->meta.columns[c], v);
        setCols.push_back(c);
        setValues.push_back(v);
    }

    vector<RID> rids = matchRows(t, s.where);
    long long count = 0;
    for (RID rid : rids) {
        Row oldRow;
        if (!t->getRow(rid, oldRow)) {
            continue;
        }
        Row newRow = oldRow;
        for (int k = 0; k < (int)setCols.size(); k++) {
            newRow[setCols[k]] = setValues[k];
        }

        bool changed = false;
        bool keyChanged = false;
        for (int c = 0; c < (int)oldRow.size(); c++) {
            if (!sameValue(oldRow[c], newRow[c])) {
                changed = true;
            }
        }
        if (!changed) {
            continue;
        }
        for (const string& pk : t->meta.primaryKey) {
            int c = t->meta.findColumn(pk);
            if (!sameValue(oldRow[c], newRow[c])) {
                keyChanged = true;
            }
        }

        // 主键变了：看看有没有子表的行引用旧的主键
        vector<ChildRows> children;
        if (keyChanged) {
            children = findChildRows(t, oldRow);
            for (const ChildRows& cr : children) {
                if (!cr.fk.onUpdateCascade) {
                    throw runtime_error("Cannot delete or update a parent row: a foreign key constraint fails ("
                                        + cr.child->meta.name + "." + cr.fk.name + ")");
                }
            }
        }

        checkRow(t, newRow, &rid);
        t->updateRow(rid, oldRow, newRow);

        // 级联更新：把子表里的外键列改成新的主键值
        for (const ChildRows& cr : children) {
            for (RID r : cr.rids) {
                Row childOld;
                if (!cr.child->getRow(r, childOld)) {
                    continue;
                }
                Row childNew = childOld;
                for (int j = 0; j < (int)cr.fk.columns.size(); j++) {
                    int from = t->meta.findColumn(cr.fk.refColumns[j]);
                    int to = cr.child->meta.findColumn(cr.fk.columns[j]);
                    childNew[to] = newRow[from];
                }
                cr.child->updateRow(r, childOld, childNew);
            }
        }
        count++;
    }
    return affectedRows(count);
}

// ======================= LOAD DATA =======================

QueryResult Executor::loadFile(const string& file, const string& table)
{
    Table* t = catalog.getTable(table);
    ifstream in(file);
    if (!in) {
        throw runtime_error("Can't open file '" + file + "'");
    }

    const vector<Column>& cols = t->meta.columns;
    string line;
    long long count = 0;
    while (getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }

        // 按逗号切开
        vector<string> parts;
        string cur;
        for (char ch : line) {
            if (ch == ',') {
                parts.push_back(cur);
                cur = "";
            } else {
                cur += ch;
            }
        }
        parts.push_back(cur);
        if (parts.size() != cols.size()) {
            throw runtime_error("Line " + to_string(count + 1) + ": column count doesn't match");
        }

        Row row;
        for (int i = 0; i < (int)cols.size(); i++) {
            Value v;
            if (parts[i] == "NULL") {
                v = makeNull(cols[i].type);
            } else if (cols[i].type == TYPE_INT) {
                v = makeInt(stoll(parts[i]));
            } else if (cols[i].type == TYPE_FLOAT) {
                v = makeFloat(stod(parts[i]));
            } else {
                v = makeString(parts[i], cols[i].type);
            }
            castValue(cols[i], v);
            row.push_back(v);
        }

        // 先只写数据，全部写完再统一建索引，比一条条插索引快得多
        t->appendRowNoIndex(row);
        count++;
    }

    t->rebuildAllIndexes();
    return affectedRows(count);
}
