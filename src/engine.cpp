#include "engine.hpp"

namespace tinydb {

namespace {

struct Out {
    std::vector<Value> v;
    std::vector<Value> ord;
};

struct Agg {
    int64_t cnt = 0;
    double sum = 0;
    bool seen = false;
    Value best;
};

struct Bucket {
    std::vector<Value> cols;
    std::vector<Value> ord;
    std::vector<Agg> a;
};

const std::vector<std::pair<ColumnRef, bool>>* sort_order;

bool outLess(const Out& a, const Out& b)
{
    for (size_t i = 0; i < sort_order->size(); i++) {
        int c = compareValue(a.ord[i], b.ord[i]);
        if (c != 0) {
            if ((*sort_order)[i].second) return c < 0;
            return c > 0;
        }
    }
    return false;
}

QueryResult errResult(std::string s)
{
    QueryResult r;
    r.error = true;
    r.error_message = s;
    r.header.push_back("!ERROR");
    r.rows.push_back({Value::text(r.error_message)});
    return r;
}

QueryResult rowsResult(size_t n)
{
    QueryResult r;
    r.header.push_back("rows");
    r.rows.push_back({Value::integer((int64_t)n)});
    return r;
}

bool ieq(const std::string& a, const std::string& b)
{
    return lower(a) == lower(b);
}

std::string safeName(std::string s)
{
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (!std::isalnum((unsigned char)c) && c != '_') s[i] = '_';
    }
    return s;
}

bool cmpop(const Value& a, const Value& b, Condition::Op op)
{
    if (a.is_null || b.is_null) return false;
    int c = compareValue(a, b);
    if (op == Condition::EQ) return c == 0;
    if (op == Condition::NE) return c != 0;
    if (op == Condition::LT) return c < 0;
    if (op == Condition::LE) return c <= 0;
    if (op == Condition::GT) return c > 0;
    if (op == Condition::GE) return c >= 0;
    return false;
}

void keepSmaller(int& has, std::vector<RID>& best, std::vector<RID> v)
{
    if (has == 0 || v.size() < best.size()) {
        best = v;
        has = 1;
    }
}

void listEntries(const std::filesystem::path& dir, std::vector<std::filesystem::path>& out)
{
    std::filesystem::directory_iterator it(dir);
    std::filesystem::directory_iterator fin;
    while (it != fin) {
        out.push_back(it->path());
        it++;
    }
}

std::string joinNames(const std::vector<std::string>& names)
{
    std::string z;
    for (size_t i = 0; i < names.size(); i++) {
        if (i) z += ", ";
        z += names[i];
    }
    return z;
}

}

Engine::Engine(std::filesystem::path data_dir, bool batch)
{
    root_ = data_dir;
    batch_ = batch;
    std::filesystem::create_directories(root_);
}

void Engine::init()
{
    std::error_code ec;
    std::filesystem::remove_all(root_, ec);
    std::filesystem::create_directories(root_);
    db_.clear();
}

std::filesystem::path Engine::dbPath() const
{
    return root_ / db_;
}

std::filesystem::path Engine::metaPath(const std::string& t) const
{
    return dbPath() / (lower(t) + ".meta");
}

std::filesystem::path Engine::dataPath(const std::string& t) const
{
    return dbPath() / (lower(t) + ".dat");
}

std::filesystem::path Engine::indexPath(const std::string& t, const IndexMeta& x) const
{
    return dbPath() / (lower(t) + ".__" + safeName(lower(x.name)) + ".idx");
}

bool Engine::setDatabase(const std::string& db)
{
    std::filesystem::path p = root_ / db;
    if (!std::filesystem::is_directory(p)) {
        std::vector<std::filesystem::path> ents;
        listEntries(root_, ents);
        for (size_t i = 0; i < ents.size(); i++) {
            if (std::filesystem::is_directory(ents[i]) && ieq(ents[i].filename().string(), db)) {
                db_ = ents[i].filename().string();
                return true;
            }
        }
        return false;
    }
    db_ = db;
    return true;
}

bool Engine::loadTable(const std::string& t, TableMeta& m) const
{
    if (db_.empty()) return false;
    if (loadMeta(metaPath(t), m)) return true;
    std::vector<std::filesystem::path> ents;
    listEntries(dbPath(), ents);
    for (size_t i = 0; i < ents.size(); i++) {
        if (ents[i].extension() == ".meta" && ieq(ents[i].stem().string(), t)) {
            return loadMeta(ents[i], m);
        }
    }
    return false;
}

bool Engine::saveTable(const TableMeta& m) const
{
    return saveMeta(metaPath(m.name), m);
}

std::vector<TableMeta> Engine::allTables() const
{
    std::vector<TableMeta> a;
    if (db_.empty() || !std::filesystem::exists(dbPath())) return a;
    std::vector<std::filesystem::path> ents;
    listEntries(dbPath(), ents);
    for (size_t i = 0; i < ents.size(); i++) {
        if (ents[i].extension() != ".meta") continue;
        TableMeta m;
        if (loadMeta(ents[i], m)) a.push_back(m);
    }
    return a;
}

std::string Engine::autoName(const TableMeta& m, const std::string& prefix) const
{
    for (int i = 0;; i++) {
        std::string n = prefix + std::to_string(i);
        bool ok = true;
        for (size_t k = 0; k < m.indexes.size(); k++) {
            if (ieq(m.indexes[k].name, n)) ok = false;
        }
        for (size_t k = 0; k < m.foreign_keys.size(); k++) {
            if (ieq(m.foreign_keys[k].name, n)) ok = false;
        }
        if (ok) return n;
    }
}

bool Engine::coerce(const Column& c, Value& v, std::string& err) const
{
    if (v.is_null) {
        v.type = c.type;
        if (!c.nullable) {
            err = "NULL is not allowed";
            return false;
        }
        return true;
    }
    if (c.type == DataType::Int) {
        if (v.type != DataType::Int) {
            err = "type mismatch";
            return false;
        }
    } else if (c.type == DataType::Float) {
        if (v.type == DataType::Int) {
            v = Value::floating((double)v.i);
        } else if (v.type != DataType::Float) {
            err = "type mismatch";
            return false;
        }
    } else {
        if (v.type != DataType::Varchar && v.type != DataType::Date) {
            err = "type mismatch";
            return false;
        }
        v.type = c.type;
        if (c.type == DataType::Date && !validDate(v.s)) {
            err = "date value is invalid";
            return false;
        }
        if (c.type == DataType::Varchar && v.s.size() > c.size) {
            err = "string too long";
            return false;
        }
    }
    return true;
}

bool Engine::rebuildIndex(const TableMeta& m, const IndexMeta& idx, std::string& err) const
{
    for (size_t i = 0; i < idx.columns.size(); i++) {
        int j = columnIndex(m, idx.columns[i]);
        if (j < 0 || m.columns[j].type != DataType::Int) {
            err = "index only supports INT";
            return false;
        }
    }
    uint32_t kc = (uint32_t)idx.columns.size();
    TableFile tf(dataPath(m.name));
    uint64_t n = tf.activeCount();
    std::vector<int64_t> keys;
    std::vector<uint32_t> pages;
    std::vector<uint16_t> slots;
    keys.reserve(n * kc);
    pages.reserve(n);
    slots.reserve(n);

    RowCursor cur(dataPath(m.name));
    RID rid;
    std::vector<char> raw;
    while (cur.next(rid, raw)) {
        std::vector<Value> row;
        if (!decodeRow(m, raw.data(), raw.size(), row)) continue;
        bool z = false;
        std::vector<int64_t> k = indexKey(m, idx, row, z);
        if (z) continue;
        keys.insert(keys.end(), k.begin(), k.end());
        pages.push_back(rid.page);
        slots.push_back(rid.slot);
    }
    if (!BPlusTree::bulkBuildFlat(indexPath(m.name, idx), kc, keys, pages, slots)) {
        err = "index build failed";
        return false;
    }
    return true;
}

bool Engine::dropIndexFile(const TableMeta& m, const IndexMeta& idx) const
{
    std::error_code ec;
    std::filesystem::remove(indexPath(m.name, idx), ec);
    return !ec;
}

bool Engine::makeIndex(TableMeta& m, IndexMeta idx, std::string& err)
{
    if (idx.columns.empty()) {
        err = "empty index";
        return false;
    }
    for (size_t i = 0; i < idx.columns.size(); i++) {
        if (columnIndex(m, idx.columns[i]) < 0) {
            err = "column not found";
            return false;
        }
    }
    if (!idx.name.empty()) {
        for (size_t i = 0; i < m.indexes.size(); i++) {
            if (ieq(m.indexes[i].name, idx.name)) {
                err = "duplicate index";
                return false;
            }
        }
    }
    for (size_t xi = 0; xi < m.indexes.size(); xi++) {
        const IndexMeta& x = m.indexes[xi];
        if (x.columns.size() != idx.columns.size()) continue;
        bool same = true;
        for (size_t i = 0; i < x.columns.size(); i++) {
            if (!ieq(x.columns[i], idx.columns[i])) same = false;
        }
        if (same && x.explicit_index && idx.explicit_index) {
            err = "duplicate index";
            return false;
        }
    }
    if (idx.name.empty()) idx.name = autoName(m, "idx_");
    if (!rebuildIndex(m, idx, err)) return false;
    m.indexes.push_back(idx);
    return saveTable(m);
}

bool Engine::addIndexEntries(const TableMeta& m, const std::vector<Value>& row, RID rid) const
{
    for (size_t i = 0; i < m.indexes.size(); i++) {
        const IndexMeta& x = m.indexes[i];
        bool z = false;
        std::vector<int64_t> k = indexKey(m, x, row, z);
        if (z) continue;
        try {
            BPlusTree tree(indexPath(m.name, x), (uint32_t)x.columns.size());
            tree.insert(k, rid);
        } catch (...) {
            return false;
        }
    }
    return true;
}

bool Engine::indexHasLiveKey(const TableMeta& m, const IndexMeta& idx, const std::vector<int64_t>& key, RID* ignore) const
{
    try {
        BPlusTree t(indexPath(m.name, idx), (uint32_t)idx.columns.size());
        std::vector<RID> ids = t.findEqual(key);
        TableFile f(dataPath(m.name));
        for (size_t i = 0; i < ids.size(); i++) {
            RID rid = ids[i];
            if (ignore != nullptr && rid == *ignore) continue;
            std::vector<char> raw;
            if (!f.get(rid, raw)) continue;
            std::vector<Value> r;
            if (!decodeRow(m, raw.data(), raw.size(), r)) continue;
            bool z = false;
            std::vector<int64_t> k = indexKey(m, idx, r, z);
            if (!z && k == key) return true;
        }
    } catch (...) {
        return false;
    }
    return false;
}

bool Engine::checkRow(const TableMeta& m, const std::vector<Value>& row, RID* self, std::string& err) const
{
    if (row.size() != m.columns.size()) {
        err = "column count mismatch";
        return false;
    }
    for (size_t i = 0; i < row.size(); i++) {
        if (row[i].is_null && !m.columns[i].nullable) {
            err = "NULL is not allowed";
            return false;
        }
    }

    for (size_t i = 0; i < m.indexes.size(); i++) {
        const IndexMeta& x = m.indexes[i];
        if (!x.unique) continue;
        bool z = false;
        std::vector<int64_t> k = indexKey(m, x, row, z);
        if (z) continue;
        if (indexHasLiveKey(m, x, k, self)) {
            err = "duplicate key";
            return false;
        }
    }

    for (size_t fi = 0; fi < m.foreign_keys.size(); fi++) {
        const ForeignKey& fk = m.foreign_keys[fi];
        bool anynull = false;
        std::vector<int64_t> k;
        for (size_t ci = 0; ci < fk.columns.size(); ci++) {
            int j = columnIndex(m, fk.columns[ci]);
            if (j < 0 || row[j].is_null) {
                anynull = true;
                break;
            }
            if (row[j].type != DataType::Int) {
                err = "foreign key type";
                return false;
            }
            k.push_back(row[j].i);
        }
        if (anynull) continue;
        TableMeta ref;
        if (!loadTable(fk.ref_table, ref)) {
            err = "foreign table missing";
            return false;
        }
        const IndexMeta* pi = nullptr;
        for (size_t i = 0; i < ref.indexes.size(); i++) {
            if (ref.indexes[i].owner == "pk") pi = &ref.indexes[i];
        }
        if (!pi || !indexHasLiveKey(ref, *pi, k, nullptr)) {
            err = "foreign key violation";
            return false;
        }
    }
    return true;
}

QueryResult Engine::createTable(const CreateTableStmt& c)
{
    if (db_.empty()) return errResult("no database selected");
    TableMeta old;
    if (loadTable(c.table, old)) return errResult("table already exists");
    TableMeta m = c.meta;
    m.name = c.table;
    if (m.columns.empty()) return errResult("empty table");

    std::set<std::string> names;
    for (size_t i = 0; i < m.columns.size(); i++) {
        Column& col = m.columns[i];
        std::string n = lower(col.name);
        if (!names.insert(n).second) return errResult("duplicate column");
        if (col.has_default) {
            std::string e;
            if (!coerce(col, col.default_value, e)) return errResult(e);
            if (col.default_value.is_null && !col.nullable) return errResult("NULL is not allowed");
        }
    }

    if (!m.primary_key.empty()) {
        for (size_t i = 0; i < m.primary_key.size(); i++) {
            int j = columnIndex(m, m.primary_key[i]);
            if (j < 0) return errResult("primary column missing");
            if (m.columns[j].type != DataType::Int) return errResult("primary key must be INT");
            m.columns[j].nullable = false;
        }
        IndexMeta x;
        x.name = "__pk";
        x.columns = m.primary_key;
        x.explicit_index = false;
        x.unique = true;
        x.owner = "pk";
        m.indexes.push_back(x);
    }

    int fno = 0;
    for (size_t fi = 0; fi < m.foreign_keys.size(); fi++) {
        ForeignKey& fk = m.foreign_keys[fi];
        if (fk.name.empty()) fk.name = "fk_" + std::to_string(fno++);
        TableMeta ref;
        if (ieq(fk.ref_table, m.name)) ref = m;
        else if (!loadTable(fk.ref_table, ref)) return errResult("foreign table missing");
        if (fk.columns.size() != fk.ref_columns.size() || fk.ref_columns.size() != ref.primary_key.size()) {
            return errResult("foreign key mismatch");
        }
        for (size_t i = 0; i < fk.columns.size(); i++) {
            int a = columnIndex(m, fk.columns[i]);
            int b = columnIndex(ref, fk.ref_columns[i]);
            if (a < 0 || b < 0 || m.columns[a].type != DataType::Int || ref.columns[b].type != DataType::Int) {
                return errResult("foreign key type");
            }
            if (!ieq(fk.ref_columns[i], ref.primary_key[i])) {
                return errResult("foreign key must reference primary key");
            }
        }
        IndexMeta x;
        x.name = "__fk_" + fk.name;
        x.columns = fk.columns;
        x.explicit_index = false;
        x.unique = false;
        x.owner = "fk:" + fk.name;
        m.indexes.push_back(x);
    }

    for (size_t ui = 0; ui < c.uniques.size(); ui++) {
        IndexMeta x;
        if (c.uniques[ui].first.empty()) x.name = autoName(m, "uq_");
        else x.name = c.uniques[ui].first;
        x.columns = c.uniques[ui].second;
        x.explicit_index = false;
        x.unique = true;
        x.owner = "unique:" + x.name;
        for (size_t i = 0; i < x.columns.size(); i++) {
            int j = columnIndex(m, x.columns[i]);
            if (j < 0 || m.columns[j].type != DataType::Int) return errResult("unique index must be INT");
        }
        m.indexes.push_back(x);
    }

    if (!TableFile::create(dataPath(m.name))) return errResult("table file create failed");
    std::string e;
    for (size_t i = 0; i < m.indexes.size(); i++) {
        if (!rebuildIndex(m, m.indexes[i], e)) {
            std::filesystem::remove(dataPath(m.name));
            return errResult(e);
        }
    }

    if (!saveTable(m)) return errResult("schema save failed");
    return {};
}

QueryResult Engine::alterTable(const AlterStmt& a)
{
    if (db_.empty()) return errResult("no database selected");
    TableMeta m;
    if (!loadTable(a.table, m)) return errResult("table not found");
    std::string e;

    if (a.kind == AlterStmt::AddIndex) {
        IndexMeta x;
        x.name = a.name;
        x.columns = a.columns;
        x.explicit_index = true;
        x.owner = "user";
        if (!makeIndex(m, x, e)) return errResult(e);
        return {};
    }

    if (a.kind == AlterStmt::DropIndex) {
        int at = -1;
        for (size_t i = 0; i < m.indexes.size(); i++) {
            IndexMeta& x = m.indexes[i];
            bool hit = !a.name.empty() && ieq(x.name, a.name);
            if (!a.columns.empty() && x.columns.size() == a.columns.size()) {
                hit = true;
                for (size_t j = 0; j < a.columns.size(); j++) {
                    if (!ieq(x.columns[j], a.columns[j])) hit = false;
                }
            }
            if (hit && (x.explicit_index || x.owner.rfind("unique:", 0) == 0)) {
                at = (int)i;
                break;
            }
        }
        if (at < 0) return errResult("index not found");
        IndexMeta x = m.indexes[at];
        dropIndexFile(m, x);
        m.indexes.erase(m.indexes.begin() + at);
        saveTable(m);
        return {};
    }

    if (a.kind == AlterStmt::AddPK) {
        if (!m.primary_key.empty()) return errResult("primary key already exists");
        for (size_t i = 0; i < a.columns.size(); i++) {
            int j = columnIndex(m, a.columns[i]);
            if (j < 0 || m.columns[j].type != DataType::Int) return errResult("primary key column");
            m.columns[j].nullable = false;
        }
        IndexMeta x;
        if (a.name.empty()) x.name = "__pk";
        else x.name = a.name;
        x.columns = a.columns;
        x.explicit_index = false;
        x.unique = true;
        x.owner = "pk";
        if (!rebuildIndex(m, x, e)) return errResult(e);
        BPlusTree opened(indexPath(m.name, x), (uint32_t)x.columns.size());
        (void)opened;
        bool dup = false;
        std::set<std::vector<int64_t>> seen;
        RowCursor cur(dataPath(m.name));
        RID rid;
        std::vector<char> raw;
        while (cur.next(rid, raw)) {
            std::vector<Value> r;
            decodeRow(m, raw.data(), raw.size(), r);
            bool z = false;
            std::vector<int64_t> k = indexKey(m, x, r, z);
            if (z || !seen.insert(k).second) {
                dup = true;
                break;
            }
        }
        if (dup) {
            dropIndexFile(m, x);
            return errResult("duplicate key");
        }
        m.primary_key = a.columns;
        m.primary_name = a.name;
        m.indexes.push_back(x);
        saveTable(m);
        return {};
    }

    if (a.kind == AlterStmt::DropPK) {
        if (m.primary_key.empty()) return errResult("primary key not found");
        std::vector<TableMeta> tables = allTables();
        for (size_t ti = 0; ti < tables.size(); ti++) {
            for (size_t fi = 0; fi < tables[ti].foreign_keys.size(); fi++) {
                if (ieq(tables[ti].foreign_keys[fi].ref_table, m.name)) {
                    return errResult("foreign key depends on primary key");
                }
            }
        }
        for (size_t i = 0; i < m.indexes.size(); i++) {
            if (m.indexes[i].owner == "pk") {
                dropIndexFile(m, m.indexes[i]);
                m.indexes.erase(m.indexes.begin() + i);
                break;
            }
        }
        m.primary_key.clear();
        m.primary_name.clear();
        saveTable(m);
        return {};
    }

    if (a.kind == AlterStmt::AddFK) {
        ForeignKey fk = a.fk;
        if (fk.name.empty()) fk.name = autoName(m, "fk_");
        TableMeta r;
        if (!loadTable(fk.ref_table, r)) return errResult("foreign table missing");
        if (fk.columns.size() != r.primary_key.size() || fk.ref_columns.size() != r.primary_key.size()) {
            return errResult("foreign key mismatch");
        }
        for (size_t i = 0; i < fk.columns.size(); i++) {
            if (!ieq(fk.ref_columns[i], r.primary_key[i])) {
                return errResult("foreign key must reference primary key");
            }
            int j = columnIndex(m, fk.columns[i]);
            if (j < 0 || m.columns[j].type != DataType::Int) return errResult("foreign key type");
        }
        m.foreign_keys.push_back(fk);
        IndexMeta x;
        x.name = "__fk_" + fk.name;
        x.columns = fk.columns;
        x.explicit_index = false;
        x.owner = "fk:" + fk.name;
        if (!rebuildIndex(m, x, e)) return errResult(e);
        m.indexes.push_back(x);

        bool bad = false;
        RowCursor cur(dataPath(m.name));
        RID rid;
        std::vector<char> raw;
        while (cur.next(rid, raw)) {
            std::vector<Value> row;
            decodeRow(m, raw.data(), raw.size(), row);
            std::string ee;
            if (!checkRow(m, row, &rid, ee) && ee.find("foreign") != std::string::npos) {
                bad = true;
                break;
            }
        }
        if (bad) {
            dropIndexFile(m, x);
            m.indexes.pop_back();
            m.foreign_keys.pop_back();
            return errResult("foreign key violation");
        }
        saveTable(m);
        return {};
    }

    if (a.kind == AlterStmt::DropFK) {
        int k = -1;
        for (size_t i = 0; i < m.foreign_keys.size(); i++) {
            if (ieq(m.foreign_keys[i].name, a.name)) k = (int)i;
        }
        if (k < 0) return errResult("foreign key not found");
        std::string owner = "fk:" + m.foreign_keys[k].name;
        for (size_t i = 0; i < m.indexes.size(); i++) {
            if (ieq(m.indexes[i].owner, owner)) {
                dropIndexFile(m, m.indexes[i]);
                m.indexes.erase(m.indexes.begin() + i);
                break;
            }
        }
        m.foreign_keys.erase(m.foreign_keys.begin() + k);
        saveTable(m);
        return {};
    }

    if (a.kind == AlterStmt::AddUnique) {
        IndexMeta x;
        if (a.name.empty()) x.name = autoName(m, "uq_");
        else x.name = a.name;
        for (size_t i = 0; i < m.indexes.size(); i++) {
            if (ieq(m.indexes[i].name, x.name)) return errResult("duplicate index");
        }
        x.columns = a.columns;
        x.explicit_index = false;
        x.unique = true;
        x.owner = "unique:" + x.name;
        std::set<std::vector<int64_t>> seen;
        bool bad = false;
        RowCursor cur(dataPath(m.name));
        RID rid;
        std::vector<char> raw;
        while (cur.next(rid, raw)) {
            std::vector<Value> r;
            decodeRow(m, raw.data(), raw.size(), r);
            bool z = false;
            std::vector<int64_t> key = indexKey(m, x, r, z);
            if (!z && !seen.insert(key).second) {
                bad = true;
                break;
            }
        }
        if (bad) return errResult("duplicate key");
        if (!rebuildIndex(m, x, e)) return errResult(e);
        m.indexes.push_back(x);
        saveTable(m);
        return {};
    }
    return errResult("unsupported alter");
}

QueryResult Engine::insertRows(const InsertStmt& s)
{
    if (db_.empty()) return errResult("no database selected");
    TableMeta m;
    if (!loadTable(s.table, m)) return errResult("table not found");
    TableFile tf(dataPath(m.name));
    size_t done = 0;
    for (size_t ri = 0; ri < s.rows.size(); ri++) {
        std::vector<Value> src = s.rows[ri];
        if (src.size() != m.columns.size()) return errResult("column count mismatch");
        for (size_t i = 0; i < src.size(); i++) {
            if (src[i].s == "__DEFAULT__" && src[i].is_null) {
                if (m.columns[i].has_default) src[i] = m.columns[i].default_value;
                else src[i] = Value::null(m.columns[i].type);
            }
            std::string e;
            if (!coerce(m.columns[i], src[i], e)) return errResult(e);
        }

        std::string e;
        if (!checkRow(m, src, nullptr, e)) return errResult(e);

        RID rid = tf.insert(encodeRow(m, src));
        if (!addIndexEntries(m, src, rid)) return errResult("index update failed");
        done++;
    }
    return rowsResult(done);
}

bool Engine::bindColumn(ColumnRef& c, const std::vector<TableMeta>& metas, std::string& err) const
{
    if (!c.table.empty()) {
        for (size_t i = 0; i < metas.size(); i++) {
            if (!ieq(metas[i].name, c.table)) continue;
            if (columnIndex(metas[i], c.name) < 0) {
                err = "column not found";
                return false;
            }
            c.table = metas[i].name;
            return true;
        }
        err = "table not found";
        return false;
    }
    int cnt = 0;
    std::string t;
    for (size_t i = 0; i < metas.size(); i++) {
        if (columnIndex(metas[i], c.name) >= 0) {
            cnt++;
            t = metas[i].name;
        }
    }
    if (cnt != 1) {
        if (cnt) err = "ambiguous column";
        else err = "column not found";
        return false;
    }
    c.table = t;
    return true;
}

bool Engine::bindSelect(SelectStmt& q, std::vector<TableMeta>& metas, std::string& err) const
{
    metas.clear();
    std::set<std::string> seen;
    for (size_t i = 0; i < q.tables.size(); i++) {
        TableMeta m;
        if (!loadTable(q.tables[i], m)) {
            err = "table not found";
            return false;
        }
        if (!seen.insert(lower(m.name)).second) {
            err = "duplicate table";
            return false;
        }
        metas.push_back(m);
        q.tables[i] = m.name;
    }

    for (size_t i = 0; i < q.selectors.size(); i++) {
        Selector& x = q.selectors[i];
        if (x.kind == Selector::Star || x.col.name == "*") continue;
        if (!bindColumn(x.col, metas, err)) return false;
    }

    for (size_t ci = 0; ci < q.where.size(); ci++) {
        Condition& c = q.where[ci];
        if (!bindColumn(c.lhs, metas, err)) return false;
        if (c.rhs.kind == Expr::Column) {
            if (!bindColumn(c.rhs.col, metas, err)) return false;
        } else if (c.op != Condition::IN_SELECT && c.op != Condition::CMP_SELECT &&
                   c.op != Condition::IS_NULL && c.op != Condition::IS_NOT_NULL) {
            const Column* col = nullptr;
            for (size_t i = 0; i < metas.size(); i++) {
                if (!ieq(metas[i].name, c.lhs.table)) continue;
                int j = columnIndex(metas[i], c.lhs.name);
                if (j >= 0) col = &metas[i].columns[j];
            }
            if (col) {
                if (c.op == Condition::IN_LIST) {
                    for (size_t i = 0; i < c.list.size(); i++) {
                        if (!coerce(*col, c.list[i], err)) return false;
                    }
                } else if (c.op != Condition::LIKE) {
                    if (!coerce(*col, c.rhs.value, err)) return false;
                } else {
                    c.rhs.value.type = col->type;
                }
            }
        }
    }

    for (size_t i = 0; i < q.group_by.size(); i++) {
        if (!bindColumn(q.group_by[i], metas, err)) return false;
    }

    for (size_t i = 0; i < q.order_by.size(); i++) {
        if (!bindColumn(q.order_by[i].first, metas, err)) return false;
    }
    return true;
}

const Value* Engine::resolve(const ColumnRef& c, const Ctx& ctx, const std::vector<TableMeta>& metas) const
{
    for (size_t i = 0; i < ctx.size(); i++) {
        if (!ieq(ctx[i].table, c.table)) continue;
        int j = columnIndex(metas[i], c.name);
        if (j >= 0) return &ctx[i].row[j];
    }
    return nullptr;
}

bool Engine::ctxHas(const Ctx& ctx, const std::string& name) const
{
    for (size_t i = 0; i < ctx.size(); i++) {
        if (ieq(ctx[i].table, name)) return true;
    }
    return false;
}

bool Engine::lookupBound(const Ctx& ctx, const std::string& table, const std::string& col, Value& v) const
{
    for (size_t i = 0; i < ctx.size(); i++) {
        if (!ieq(ctx[i].table, table)) continue;
        TableMeta rm;
        if (!loadTable(ctx[i].table, rm)) continue;
        int j = columnIndex(rm, col);
        if (j < 0) continue;
        v = ctx[i].row[j];
        return true;
    }
    return false;
}

bool Engine::condReady(const Condition& c, const Ctx& ctx) const
{
    if (!ctxHas(ctx, c.lhs.table)) return false;
    if (c.rhs.kind == Expr::Column && !ctxHas(ctx, c.rhs.col.table)) return false;
    return true;
}

bool Engine::like(const std::string& s, const std::string& p) const
{
    std::vector<char> dp(p.size() + 1, 0);
    std::vector<char> nd(p.size() + 1, 0);
    dp[0] = 1;
    for (size_t j = 1; j <= p.size() && p[j - 1] == '%'; j++) dp[j] = 1;
    for (size_t si = 0; si < s.size(); si++) {
        char ch = s[si];
        for (size_t j = 0; j < nd.size(); j++) nd[j] = 0;
        for (size_t j = 1; j <= p.size(); j++) {
            if (p[j - 1] == '%') nd[j] = nd[j - 1] || dp[j];
            else if (p[j - 1] == '_' || p[j - 1] == ch) nd[j] = dp[j - 1];
        }
        dp.swap(nd);
    }
    return dp[p.size()];
}

bool Engine::evalCond(const Condition& c, const Ctx& ctx, const std::vector<TableMeta>& metas,
                      const std::unordered_map<const SelectStmt*, std::vector<Value>>& subs) const
{
    const Value* a = resolve(c.lhs, ctx, metas);
    if (!a) return true;

    if (c.op == Condition::IS_NULL) return a->is_null;
    if (c.op == Condition::IS_NOT_NULL) return !a->is_null;

    if (c.op == Condition::LIKE) {
        if (a->is_null || c.rhs.value.is_null) return false;
        return like(a->s, c.rhs.value.s);
    }

    if (c.op == Condition::IN_LIST) {
        for (size_t i = 0; i < c.list.size(); i++) {
            Value v = c.list[i];
            if (v.type != a->type) {
                if (a->type == DataType::Float && v.type == DataType::Int) v = Value::floating((double)v.i);
                else continue;
            }
            if (sameValue(*a, v)) return true;
        }
        return false;
    }

    if (c.op == Condition::IN_SELECT) {
        std::unordered_map<const SelectStmt*, std::vector<Value>>::const_iterator it = subs.find(c.subquery);
        if (it == subs.end()) return false;
        for (size_t i = 0; i < it->second.size(); i++) {
            if (it->second[i].type == a->type && sameValue(*a, it->second[i])) return true;
        }
        return false;
    }

    if (c.op == Condition::CMP_SELECT) {
        std::unordered_map<const SelectStmt*, std::vector<Value>>::const_iterator it = subs.find(c.subquery);
        if (it == subs.end() || it->second.size() != 1) return false;
        Value b = it->second[0];
        if (b.type != a->type && a->type == DataType::Float && b.type == DataType::Int) {
            b = Value::floating((double)b.i);
        }
        if (b.type != a->type) return false;
        return cmpop(*a, b, c.sub_op);
    }

    Value b;
    if (c.rhs.kind == Expr::Column) {
        const Value* x = resolve(c.rhs.col, ctx, metas);
        if (!x) return true;
        b = *x;
    } else {
        b = c.rhs.value;
    }
    if (b.type != a->type) {
        if (a->type == DataType::Float && b.type == DataType::Int) b = Value::floating((double)b.i);
        else return false;
    }
    return cmpop(*a, b, c.op);
}

std::pair<bool, std::vector<RID>> Engine::candidates(const std::string& table, const TableMeta& m,
                                                     const SelectStmt& q, const Ctx& ctx) const
{
    int has_best = 0;
    std::vector<RID> best;
    for (size_t ii = 0; ii < m.indexes.size(); ii++) {
        const IndexMeta& idx = m.indexes[ii];
        if (idx.columns.size() == 1) {
            const std::string& ic = idx.columns[0];
            bool any = false;
            bool exact = false;
            int64_t lo = std::numeric_limits<int64_t>::min();
            int64_t hi = std::numeric_limits<int64_t>::max();
            bool li = true;
            bool hii = true;
            for (size_t ci = 0; ci < q.where.size(); ci++) {
                const Condition& c = q.where[ci];
                if (!ieq(c.lhs.table, table) || !ieq(c.lhs.name, ic)) continue;
                Value v;
                bool got = false;
                if (c.rhs.kind == Expr::Literal) {
                    v = c.rhs.value;
                    got = true;
                }
                if (c.rhs.kind == Expr::Column && ctxHas(ctx, c.rhs.col.table)) {
                    if (lookupBound(ctx, c.rhs.col.table, c.rhs.col.name, v)) got = true;
                }
                if (!got || v.is_null || v.type != DataType::Int) continue;
                if (c.op == Condition::EQ) {
                    lo = v.i;
                    hi = v.i;
                    li = true;
                    hii = true;
                    any = true;
                    exact = true;
                } else if (c.op == Condition::GT) {
                    if (v.i > lo || (v.i == lo && li)) {
                        lo = v.i;
                        li = false;
                    }
                    any = true;
                } else if (c.op == Condition::GE) {
                    if (v.i > lo) {
                        lo = v.i;
                        li = true;
                    }
                    any = true;
                } else if (c.op == Condition::LT) {
                    if (v.i < hi || (v.i == hi && hii)) {
                        hi = v.i;
                        hii = false;
                    }
                    any = true;
                } else if (c.op == Condition::LE) {
                    if (v.i < hi) {
                        hi = v.i;
                        hii = true;
                    }
                    any = true;
                }
            }
            if (!any) {
                for (size_t ci = 0; ci < q.where.size(); ci++) {
                    const Condition& c = q.where[ci];
                    if (c.op != Condition::EQ || c.rhs.kind != Expr::Column) continue;
                    if (!(ieq(c.rhs.col.table, table) && ieq(c.rhs.col.name, ic) && ctxHas(ctx, c.lhs.table))) {
                        continue;
                    }
                    for (size_t ri = 0; ri < ctx.size(); ri++) {
                        if (!ieq(ctx[ri].table, c.lhs.table)) continue;
                        TableMeta rm;
                        if (!loadTable(ctx[ri].table, rm)) continue;
                        int j = columnIndex(rm, c.lhs.name);
                        if (j < 0) continue;
                        if (ctx[ri].row[j].is_null || ctx[ri].row[j].type != DataType::Int) continue;
                        lo = ctx[ri].row[j].i;
                        hi = ctx[ri].row[j].i;
                        li = true;
                        hii = true;
                        any = true;
                        exact = true;
                        break;
                    }
                }
            }
            if (any) {
                try {
                    BPlusTree t(indexPath(m.name, idx), 1);
                    if (lo > hi || (lo == hi && (!li || !hii))) {
                        keepSmaller(has_best, best, std::vector<RID>());
                    } else if (exact) {
                        std::vector<int64_t> key;
                        key.push_back(lo);
                        keepSmaller(has_best, best, t.findEqual(key));
                    } else {
                        keepSmaller(has_best, best, t.findRange(lo, li, hi, hii));
                    }
                } catch (...) {
                }
            }
        }

        std::vector<int64_t> key;
        bool ok = true;
        for (size_t col_i = 0; col_i < idx.columns.size(); col_i++) {
            const std::string& ic = idx.columns[col_i];
            bool got = false;
            for (size_t ci = 0; ci < q.where.size(); ci++) {
                const Condition& c = q.where[ci];
                if (c.op != Condition::EQ) continue;
                if (ieq(c.lhs.table, table) && ieq(c.lhs.name, ic)) {
                    Value v;
                    if (c.rhs.kind == Expr::Literal) {
                        v = c.rhs.value;
                    } else if (ctxHas(ctx, c.rhs.col.table)) {
                        lookupBound(ctx, c.rhs.col.table, c.rhs.col.name, v);
                    } else {
                        continue;
                    }
                    if (!v.is_null && v.type == DataType::Int) {
                        key.push_back(v.i);
                        got = true;
                    }
                } else if (c.rhs.kind == Expr::Column && ieq(c.rhs.col.table, table) &&
                           ieq(c.rhs.col.name, ic) && ctxHas(ctx, c.lhs.table)) {
                    for (size_t ri = 0; ri < ctx.size(); ri++) {
                        if (!ieq(ctx[ri].table, c.lhs.table)) continue;
                        TableMeta rm;
                        if (!loadTable(ctx[ri].table, rm)) continue;
                        int j = columnIndex(rm, c.lhs.name);
                        if (j < 0) continue;
                        if (ctx[ri].row[j].is_null || ctx[ri].row[j].type != DataType::Int) continue;
                        key.push_back(ctx[ri].row[j].i);
                        got = true;
                        break;
                    }
                }
                if (got) break;
            }
            if (!got) {
                ok = false;
                break;
            }
        }
        if (ok) {
            try {
                BPlusTree t(indexPath(m.name, idx), (uint32_t)idx.columns.size());
                keepSmaller(has_best, best, t.findEqual(key));
            } catch (...) {
            }
        }
        if (has_best && best.empty()) break;
    }
    if (has_best) return {true, best};
    return {false, {}};
}

void Engine::joinStep(const SelectStmt& q, const std::vector<TableMeta>& metas, size_t depth, Ctx& ctx,
                      const std::unordered_map<const SelectStmt*, std::vector<Value>>& subs,
                      std::vector<Ctx>& hits, std::unordered_set<uint64_t>& seen,
                      const TableMeta& m, RID rid, const std::vector<char>& raw) const
{
    uint64_t key = ((uint64_t)rid.page << 16) | rid.slot;
    if (!seen.insert(key).second) return;
    std::vector<Value> row;
    if (!decodeRow(m, raw.data(), raw.size(), row)) return;

    BoundRow br;
    br.table = m.name;
    br.rid = rid;
    br.row = row;
    ctx.push_back(br);

    for (size_t i = 0; i < q.where.size(); i++) {
        if (condReady(q.where[i], ctx) && !evalCond(q.where[i], ctx, metas, subs)) {
            ctx.pop_back();
            return;
        }
    }

    enumerate(q, metas, depth + 1, ctx, subs, hits);
    ctx.pop_back();
}

void Engine::enumerate(const SelectStmt& q, const std::vector<TableMeta>& metas, size_t depth, Ctx& ctx,
                       const std::unordered_map<const SelectStmt*, std::vector<Value>>& subs,
                       std::vector<Ctx>& hits) const
{
    if (depth == q.tables.size()) {
        for (size_t i = 0; i < q.where.size(); i++) {
            if (!evalCond(q.where[i], ctx, metas, subs)) return;
        }
        hits.push_back(ctx);
        return;
    }

    const TableMeta& m = metas[depth];
    TableFile tf(dataPath(m.name));
    std::pair<bool, std::vector<RID>> cand = candidates(m.name, m, q, ctx);
    const std::vector<RID>& ids = cand.second;
    std::unordered_set<uint64_t> seen;
    if (cand.first) {
        for (size_t i = 0; i < ids.size(); i++) {
            std::vector<char> raw;
            if (tf.get(ids[i], raw)) {
                joinStep(q, metas, depth, ctx, subs, hits, seen, m, ids[i], raw);
            }
        }
    } else {
        RowCursor cur(dataPath(m.name));
        RID rid;
        std::vector<char> raw;
        while (cur.next(rid, raw)) {
            joinStep(q, metas, depth, ctx, subs, hits, seen, m, rid, raw);
        }
    }
}

QueryResult Engine::runSelect(const SelectStmt& in)
{
    SelectStmt q = in;
    std::vector<TableMeta> metas;
    std::string e;
    if (!bindSelect(q, metas, e)) return errResult(e);

    std::unordered_map<const SelectStmt*, std::vector<Value>> subs;
    for (size_t i = 0; i < q.where.size(); i++) {
        if (!q.where[i].subquery) continue;
        QueryResult rr = runSelect(*q.where[i].subquery);
        if (rr.error) return rr;
        std::vector<Value> v;
        for (size_t r = 0; r < rr.rows.size(); r++) {
            if (rr.rows[r].size() == 1) v.push_back(rr.rows[r][0]);
        }
        subs[q.where[i].subquery] = v;
    }

    bool agg = !q.group_by.empty();
    for (size_t i = 0; i < q.selectors.size(); i++) {
        if (q.selectors[i].kind == Selector::Aggregate) agg = true;
    }

    std::vector<Out> out;
    Ctx ctx;
    std::vector<Ctx> hits;
    enumerate(q, metas, 0, ctx, subs, hits);

    if (!agg) {
        for (size_t hi = 0; hi < hits.size(); hi++) {
            const Ctx& c = hits[hi];
            Out o;
            for (size_t si = 0; si < q.selectors.size(); si++) {
                const Selector& s = q.selectors[si];
                if (s.kind == Selector::Star) {
                    for (size_t ti = 0; ti < c.size(); ti++) {
                        for (size_t vi = 0; vi < c[ti].row.size(); vi++) o.v.push_back(c[ti].row[vi]);
                    }
                } else {
                    const Value* v = resolve(s.col, c, metas);
                    if (v) o.v.push_back(*v);
                }
            }

            for (size_t oi = 0; oi < q.order_by.size(); oi++) {
                const Value* v = resolve(q.order_by[oi].first, c, metas);
                if (v) o.ord.push_back(*v);
                else o.ord.push_back(Value::null(DataType::Int));
            }
            out.push_back(o);
        }
    } else {
        std::map<std::string, Bucket> groups;
        if (q.group_by.empty()) groups[""] = Bucket();
        for (size_t hi = 0; hi < hits.size(); hi++) {
            const Ctx& c = hits[hi];
            std::string key;
            for (size_t gi = 0; gi < q.group_by.size(); gi++) {
                const Value* v = resolve(q.group_by[gi], c, metas);
                std::string z = "NULL";
                if (v) z = valueText(*v);
                key += std::to_string(z.size());
                key += ":";
                key += z;
                key += "|";
            }
            Bucket& b = groups[key];
            if (b.a.empty()) {
                b.a.resize(q.selectors.size());
                b.cols.resize(q.selectors.size());
                for (size_t i = 0; i < q.selectors.size(); i++) {
                    if (q.selectors[i].kind != Selector::Column) continue;
                    const Value* v = resolve(q.selectors[i].col, c, metas);
                    if (v) b.cols[i] = *v;
                }
                for (size_t oi = 0; oi < q.order_by.size(); oi++) {
                    const Value* v = resolve(q.order_by[oi].first, c, metas);
                    if (v) b.ord.push_back(*v);
                    else b.ord.push_back(Value::null(DataType::Int));
                }
            }

            for (size_t i = 0; i < q.selectors.size(); i++) {
                const Selector& s = q.selectors[i];
                if (s.kind != Selector::Aggregate) continue;
                Agg& st = b.a[i];
                if (s.func == "COUNT" && s.col.name == "*") {
                    st.cnt++;
                    continue;
                }
                const Value* v = resolve(s.col, c, metas);
                if (!v || v->is_null) continue;

                st.cnt++;
                if (s.func == "SUM" || s.func == "AVG") {
                    if (v->type == DataType::Int) st.sum += (double)v->i;
                    else st.sum += v->f;
                }

                if (s.func == "MIN" || s.func == "MAX") {
                    bool better = false;
                    if (!st.seen) better = true;
                    else if (s.func == "MIN") better = compareValue(*v, st.best) < 0;
                    else better = compareValue(*v, st.best) > 0;
                    if (better) st.best = *v;
                    st.seen = true;
                }
            }
        }

        std::map<std::string, Bucket>::iterator it;
        for (it = groups.begin(); it != groups.end(); ++it) {
            Bucket& b = it->second;
            if (b.a.empty()) {
                b.a.resize(q.selectors.size());
                b.cols.resize(q.selectors.size());
            }
            Out o;
            o.ord = b.ord;
            for (size_t i = 0; i < q.selectors.size(); i++) {
                const Selector& s = q.selectors[i];
                if (s.kind == Selector::Column) {
                    o.v.push_back(b.cols[i]);
                    continue;
                }
                if (s.kind != Selector::Aggregate) continue;
                Agg& st = b.a[i];
                if (s.func == "COUNT") {
                    o.v.push_back(Value::integer(st.cnt));
                } else if (s.func == "SUM") {
                    DataType t = DataType::Int;
                    for (size_t mi = 0; mi < metas.size(); mi++) {
                        if (!ieq(metas[mi].name, s.col.table)) continue;
                        int cj = columnIndex(metas[mi], s.col.name);
                        if (cj >= 0) t = metas[mi].columns[cj].type;
                    }
                    if (!st.cnt) o.v.push_back(Value::null(t));
                    else if (t == DataType::Int) o.v.push_back(Value::integer((int64_t)st.sum));
                    else o.v.push_back(Value::floating(st.sum));
                } else if (s.func == "AVG") {
                    if (st.cnt) o.v.push_back(Value::floating(st.sum / st.cnt));
                    else o.v.push_back(Value::null(DataType::Float));
                } else {
                    DataType t = DataType::Int;
                    for (size_t mi = 0; mi < metas.size(); mi++) {
                        if (!ieq(metas[mi].name, s.col.table)) continue;
                        int cj = columnIndex(metas[mi], s.col.name);
                        if (cj >= 0) t = metas[mi].columns[cj].type;
                    }
                    if (st.seen) o.v.push_back(st.best);
                    else o.v.push_back(Value::null(t));
                }
            }
            out.push_back(o);
        }
    }

    if (!q.order_by.empty()) {
        sort_order = &q.order_by;
        std::stable_sort(out.begin(), out.end(), outLess);
    }

    size_t off = 0;
    if (q.has_offset) off = q.offset_num;
    size_t lim = std::numeric_limits<size_t>::max();
    if (q.has_limit) lim = q.limit_num;

    QueryResult r;
    for (size_t si = 0; si < q.selectors.size(); si++) {
        const Selector& s = q.selectors[si];
        if (s.kind == Selector::Star) {
            for (size_t mi = 0; mi < metas.size(); mi++) {
                for (size_t ci = 0; ci < metas[mi].columns.size(); ci++) {
                    if (q.tables.size() == 1) r.header.push_back(metas[mi].columns[ci].name);
                    else r.header.push_back(metas[mi].name + "." + metas[mi].columns[ci].name);
                }
            }
        } else {
            r.header.push_back(s.header);
        }
    }

    for (size_t i = off; i < out.size() && r.rows.size() < lim; i++) {
        r.rows.push_back(out[i].v);
    }
    return r;
}

std::vector<RID> Engine::matchingRows(const TableMeta& m, const std::vector<Condition>& where, std::string& err)
{
    SelectStmt q;
    q.tables.push_back(m.name);
    Selector star;
    star.kind = Selector::Star;
    star.header = "*";
    q.selectors.push_back(star);
    q.where = where;
    std::vector<TableMeta> metas;
    if (!bindSelect(q, metas, err)) return {};

    std::unordered_map<const SelectStmt*, std::vector<Value>> subs;
    for (size_t i = 0; i < q.where.size(); i++) {
        if (!q.where[i].subquery) continue;
        QueryResult rr = runSelect(*q.where[i].subquery);
        if (rr.error) {
            err = rr.error_message;
            return {};
        }
        for (size_t r = 0; r < rr.rows.size(); r++) {
            if (rr.rows[r].size() == 1) subs[q.where[i].subquery].push_back(rr.rows[r][0]);
        }
    }
    std::vector<Ctx> hits;
    Ctx ctx;
    enumerate(q, metas, 0, ctx, subs, hits);
    std::vector<RID> ids;
    for (size_t i = 0; i < hits.size(); i++) ids.push_back(hits[i][0].rid);
    return ids;
}

bool Engine::incomingRows(const TableMeta& target, const std::vector<Value>& row,
                          std::vector<FkHit>& hits) const
{
    std::vector<TableMeta> tables = allTables();
    for (size_t ti = 0; ti < tables.size(); ti++) {
        const TableMeta& child = tables[ti];
        for (size_t fi = 0; fi < child.foreign_keys.size(); fi++) {
            const ForeignKey& fk = child.foreign_keys[fi];
            if (!ieq(fk.ref_table, target.name)) continue;
            std::vector<Value> vals;
            for (size_t i = 0; i < fk.ref_columns.size(); i++) {
                int j = columnIndex(target, fk.ref_columns[i]);
                vals.push_back(row[j]);
            }
            std::vector<RID> ids;
            RowCursor cur(dataPath(child.name));
            RID rid;
            std::vector<char> raw;
            while (cur.next(rid, raw)) {
                std::vector<Value> r;
                decodeRow(child, raw.data(), raw.size(), r);
                bool same = true;
                for (size_t i = 0; i < fk.columns.size(); i++) {
                    int j = columnIndex(child, fk.columns[i]);
                    if (r[j].is_null || !sameValue(r[j], vals[i])) {
                        same = false;
                        break;
                    }
                }
                if (same) ids.push_back(rid);
            }
            if (!ids.empty()) {
                FkHit hit;
                hit.table = child;
                hit.fk = fk;
                hit.ids = ids;
                hits.push_back(hit);
            }
        }
    }
    return true;
}

bool Engine::deleteOne(const TableMeta& m, RID rid, const std::vector<Value>& row, std::string& err)
{
    std::vector<FkHit> hits;
    incomingRows(m, row, hits);
    for (size_t hi = 0; hi < hits.size(); hi++) {
        TableMeta& cm = hits[hi].table;
        ForeignKey& fk = hits[hi].fk;
        std::vector<RID>& ids = hits[hi].ids;
        if (!fk.on_delete_cascade) {
            err = "foreign key violation";
            return false;
        }
        TableFile cf(dataPath(cm.name));
        for (size_t i = 0; i < ids.size(); i++) {
            std::vector<char> raw;
            if (!cf.get(ids[i], raw)) continue;
            std::vector<Value> rr;
            decodeRow(cm, raw.data(), raw.size(), rr);
            if (!deleteOne(cm, ids[i], rr, err)) return false;
        }
    }
    TableFile tf(dataPath(m.name));
    return tf.erase(rid);
}

QueryResult Engine::deleteRows(const DeleteStmt& s)
{
    if (db_.empty()) return errResult("no database selected");
    TableMeta m;
    if (!loadTable(s.table, m)) return errResult("table not found");
    std::string e;
    std::vector<RID> ids = matchingRows(m, s.where, e);
    if (!e.empty()) return errResult(e);
    TableFile tf(dataPath(m.name));
    size_t n = 0;
    for (size_t i = 0; i < ids.size(); i++) {
        std::vector<char> raw;
        if (!tf.get(ids[i], raw)) continue;
        std::vector<Value> row;
        decodeRow(m, raw.data(), raw.size(), row);
        if (!deleteOne(m, ids[i], row, e)) return errResult(e);
        n++;
    }
    return rowsResult(n);
}

QueryResult Engine::updateRows(const UpdateStmt& s)
{
    if (db_.empty()) return errResult("no database selected");
    TableMeta m;
    if (!loadTable(s.table, m)) return errResult("table not found");
    std::string e;
    std::vector<RID> ids = matchingRows(m, s.where, e);
    if (!e.empty()) return errResult(e);

    std::vector<std::pair<int, Value>> set;
    for (size_t i = 0; i < s.set.size(); i++) {
        int j = columnIndex(m, s.set[i].first);
        if (j < 0) return errResult("column not found");
        Value v = s.set[i].second;
        if (!coerce(m.columns[j], v, e)) return errResult(e);
        set.push_back({j, v});
    }

    TableFile tf(dataPath(m.name));
    size_t n = 0;
    for (size_t i = 0; i < ids.size(); i++) {
        RID rid = ids[i];
        std::vector<char> raw;
        if (!tf.get(rid, raw)) continue;
        std::vector<Value> old;
        decodeRow(m, raw.data(), raw.size(), old);
        std::vector<Value> neu = old;
        bool changed = false;
        for (size_t k = 0; k < set.size(); k++) {
            if (!sameValue(neu[set[k].first], set[k].second)) {
                neu[set[k].first] = set[k].second;
                changed = true;
            }
        }
        if (!changed) continue;

        std::vector<FkHit> hits;
        incomingRows(m, old, hits);
        for (size_t hi = 0; hi < hits.size(); hi++) {
            ForeignKey& fk = hits[hi].fk;
            bool keychanged = false;
            for (size_t rc = 0; rc < fk.ref_columns.size(); rc++) {
                int j = columnIndex(m, fk.ref_columns[rc]);
                if (!sameValue(old[j], neu[j])) keychanged = true;
            }
            if (keychanged && !fk.on_update_cascade) return errResult("foreign key violation");
        }
        if (!checkRow(m, neu, &rid, e)) return errResult(e);
        RID nr = tf.update(rid, encodeRow(m, neu));
        if (!addIndexEntries(m, neu, nr)) return errResult("index update failed");
        for (size_t hi = 0; hi < hits.size(); hi++) {
            TableMeta& cm = hits[hi].table;
            ForeignKey& fk = hits[hi].fk;
            if (!fk.on_update_cascade) continue;
            TableFile cf(dataPath(cm.name));
            std::vector<RID>& cids = hits[hi].ids;
            for (size_t ci = 0; ci < cids.size(); ci++) {
                std::vector<char> rr;
                if (!cf.get(cids[ci], rr)) continue;
                std::vector<Value> crow;
                decodeRow(cm, rr.data(), rr.size(), crow);
                for (size_t k = 0; k < fk.columns.size(); k++) {
                    int cj = columnIndex(cm, fk.columns[k]);
                    int pj = columnIndex(m, fk.ref_columns[k]);
                    crow[cj] = neu[pj];
                }
                RID cn = cf.update(cids[ci], encodeRow(cm, crow));
                addIndexEntries(cm, crow, cn);
            }
        }
        n++;
    }
    return rowsResult(n);
}

QueryResult Engine::bulkLoad(const std::string& file, const std::string& table, const std::string& db)
{
    if (!db.empty() && !setDatabase(db)) return errResult("database not found");
    if (db_.empty()) return errResult("no database selected");
    TableMeta m;
    if (!loadTable(table, m)) return errResult("table not found");
    std::ifstream in(file);
    if (!in) return errResult("input file not found");
    TableFile::Appender ap(dataPath(m.name));
    std::string line;
    size_t n = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> parts;
        std::string cur;
        for (size_t i = 0; i < line.size(); i++) {
            if (line[i] == ',') {
                parts.push_back(cur);
                cur.clear();
            } else {
                cur += line[i];
            }
        }
        parts.push_back(cur);
        if (parts.size() != m.columns.size()) return errResult("column count mismatch");
        std::vector<Value> row;
        for (size_t i = 0; i < parts.size(); i++) {
            Value v;
            if (upper(parts[i]) == "NULL") {
                v = Value::null(m.columns[i].type);
            } else if (m.columns[i].type == DataType::Int) {
                v = Value::integer(std::stoll(parts[i]));
            } else if (m.columns[i].type == DataType::Float) {
                v = Value::floating(std::stod(parts[i]));
            } else {
                v = Value::text(parts[i], m.columns[i].type);
            }
            std::string e;
            if (!coerce(m.columns[i], v, e)) return errResult(e);
            row.push_back(v);
        }
        ap.append(encodeRow(m, row));
        n++;
    }
    ap.flush();
    std::string e;
    for (size_t i = 0; i < m.indexes.size(); i++) {
        if (!rebuildIndex(m, m.indexes[i], e)) return errResult(e);
    }
    return rowsResult(n);
}

QueryResult Engine::explain(const SelectStmt& in)
{
    SelectStmt q = in;
    std::vector<TableMeta> metas;
    std::string e;
    if (!bindSelect(q, metas, e)) return errResult(e);
    QueryResult r;
    r.header.push_back("plan");
    for (size_t i = 0; i < metas.size(); i++) {
        std::string line = "Scan " + metas[i].name;
        for (size_t xi = 0; xi < metas[i].indexes.size(); xi++) {
            const IndexMeta& x = metas[i].indexes[xi];
            for (size_t ci = 0; ci < q.where.size(); ci++) {
                const Condition& c = q.where[ci];
                if (c.op == Condition::EQ && c.rhs.kind == Expr::Literal &&
                    ieq(c.lhs.table, metas[i].name) && ieq(c.lhs.name, x.columns[0])) {
                    line = "IndexSeek " + metas[i].name + " using " + x.name;
                    break;
                }
            }
        }
        r.rows.push_back({Value::text(line)});
    }
    if (q.tables.size() > 1) {
        r.rows.push_back({Value::text("Join in FROM order with index lookup when possible")});
    }
    if (!q.where.empty()) {
        r.rows.push_back({Value::text("Filter predicates as soon as their columns are available")});
    }
    return r;
}

QueryResult Engine::execute(const Statement& s)
{
    try {
        if (s.kind == Statement::CreateDB) {
            std::filesystem::path p = root_ / s.name;
            if (std::filesystem::exists(p)) return errResult("database already exists");
            std::filesystem::create_directories(p);
            return {};
        }

        if (s.kind == Statement::DropDB) {
            std::filesystem::path p = root_ / s.name;
            if (!std::filesystem::exists(p)) {
                std::vector<std::filesystem::path> ents;
                listEntries(root_, ents);
                for (size_t i = 0; i < ents.size(); i++) {
                    if (std::filesystem::is_directory(ents[i]) && ieq(ents[i].filename().string(), s.name)) {
                        p = ents[i];
                    }
                }
            }
            if (!std::filesystem::exists(p)) return errResult("database not found");
            std::filesystem::remove_all(p);
            if (ieq(db_, s.name)) db_.clear();
            return {};
        }

        if (s.kind == Statement::ShowDBs) {
            QueryResult r;
            r.header.push_back("DATABASES");
            std::vector<std::filesystem::path> ents;
            listEntries(root_, ents);
            for (size_t i = 0; i < ents.size(); i++) {
                if (std::filesystem::is_directory(ents[i])) {
                    r.rows.push_back({Value::text(ents[i].filename().string())});
                }
            }
            return r;
        }

        if (s.kind == Statement::UseDB) {
            if (!setDatabase(s.name)) return errResult("database not found");
            return {};
        }

        if (s.kind == Statement::ShowTables) {
            if (db_.empty()) return errResult("no database selected");
            QueryResult r;
            r.header.push_back("TABLES");
            std::vector<TableMeta> tables = allTables();
            for (size_t i = 0; i < tables.size(); i++) {
                r.rows.push_back({Value::text(tables[i].name)});
            }
            return r;
        }

        if (s.kind == Statement::CreateTable) return createTable(s.create_table);

        if (s.kind == Statement::DropTable) {
            if (db_.empty()) return errResult("no database selected");
            TableMeta m;
            if (!loadTable(s.name, m)) return errResult("table not found");
            std::vector<TableMeta> tables = allTables();
            for (size_t ti = 0; ti < tables.size(); ti++) {
                if (ieq(tables[ti].name, m.name)) continue;
                for (size_t fi = 0; fi < tables[ti].foreign_keys.size(); fi++) {
                    if (ieq(tables[ti].foreign_keys[fi].ref_table, m.name)) {
                        return errResult("foreign key depends on table");
                    }
                }
            }
            for (size_t i = 0; i < m.indexes.size(); i++) dropIndexFile(m, m.indexes[i]);
            std::filesystem::remove(dataPath(m.name));
            std::filesystem::remove(metaPath(m.name));
            return {};
        }

        if (s.kind == Statement::DescTable) {
            TableMeta m;
            if (!loadTable(s.name, m)) return errResult("table not found");
            QueryResult r;
            r.header.push_back("Field");
            r.header.push_back("Type");
            r.header.push_back("Null");
            r.header.push_back("Default");
            for (size_t i = 0; i < m.columns.size(); i++) {
                const Column& c = m.columns[i];
                std::string nulls = "NO";
                if (c.nullable) nulls = "YES";
                Value def = Value::text("NULL");
                if (c.has_default) def = Value::text(valueText(c.default_value));
                r.rows.push_back({Value::text(c.name), Value::text(typeName(c)), Value::text(nulls), def});
            }

            if (!m.primary_key.empty()) {
                std::string z = "PRIMARY KEY";
                if (m.primary_name.empty()) z += " ";
                else z += " " + m.primary_name;
                z += "(";
                z += joinNames(m.primary_key);
                z += ");";
                r.extra_lines.push_back(z);
            }

            for (size_t i = 0; i < m.foreign_keys.size(); i++) {
                const ForeignKey& f = m.foreign_keys[i];
                std::string z = "FOREIGN KEY";
                if (!f.name.empty()) z += " " + f.name;
                z += "(";
                z += joinNames(f.columns);
                z += ") REFERENCES ";
                z += f.ref_table;
                z += "(";
                z += joinNames(f.ref_columns);
                z += ");";
                r.extra_lines.push_back(z);
            }

            for (size_t i = 0; i < m.indexes.size(); i++) {
                const IndexMeta& x = m.indexes[i];
                if (x.owner.rfind("unique:", 0) != 0) continue;
                std::string z = "UNIQUE (";
                z += joinNames(x.columns);
                z += ");";
                r.extra_lines.push_back(z);
            }

            for (size_t i = 0; i < m.indexes.size(); i++) {
                const IndexMeta& x = m.indexes[i];
                if (!x.explicit_index) continue;
                std::string z = "INDEX (";
                z += joinNames(x.columns);
                z += ");";
                r.extra_lines.push_back(z);
            }
            return r;
        }

        if (s.kind == Statement::Alter || s.kind == Statement::CreateIndex || s.kind == Statement::DropIndex) {
            return alterTable(s.alter);
        }

        if (s.kind == Statement::Load) return bulkLoad(s.load.file, s.load.table);

        if (s.kind == Statement::Insert) return insertRows(s.insert);

        if (s.kind == Statement::Delete) return deleteRows(s.del);

        if (s.kind == Statement::Update) return updateRows(s.update);

        if (s.kind == Statement::Select) return runSelect(*s.select);

        if (s.kind == Statement::Explain) return explain(*s.select);
    } catch (const std::exception& e) {
        return errResult(e.what());
    }
    return errResult("unsupported statement");
}

}
