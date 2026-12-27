#include "query/executor.h"

#include <algorithm>
#include <climits>
#include <map>
#include <stdexcept>

using namespace std;

// SELECT 的整体流程：
//   1. 绑定：把每个列名换成 (第几张表, 第几列)；子查询先执行，结果当常量
//   2. 枚举：按 FROM 的顺序一张表一张表地取行（能用索引就用索引，否则全表扫描），
//      每个条件在它用到的最后一张表取到行之后马上判断，不满足就不往下走（谓词下推）
//   3. 每凑齐一整行：不聚合就直接投影，聚合就累加到对应的组里
//   4. 排序、OFFSET / LIMIT，生成结果

struct AggState {
    long long count = 0;
    long long intSum = 0;
    double floatSum = 0;
    bool hasBest = false;
    Value best;          // MIN / MAX
};

struct Group {
    bool started = false;
    Row first;           // 非聚合的列，取这个组的第一行
    Row orderKey;
    vector<AggState> aggs;
};

struct SelectState {
    SelectStmt* q = nullptr;
    vector<Table*> tables;
    vector<int> condDepth;   // 每个条件在第几张表取到行以后就可以判断

    // 当前正在拼的那一行：每张表各取了哪一行
    vector<Row> rows;
    vector<RID> rids;

    // DELETE / UPDATE 只想知道哪些行满足条件
    bool planning = false;
    bool onlyRids = false;
    vector<RID> matched;

    bool isAgg = false;
    vector<Row> outRows;     // 不聚合时的结果
    vector<Row> outKeys;     // 每个结果行的排序键
    map<string, Group> groups;
};

// ======================= 1. 绑定 =======================

static void bindColumn(SelectState& st, ColumnRef& col)
{
    if (col.table != "") {
        for (int t = 0; t < (int)st.tables.size(); t++) {
            if (sameName(st.tables[t]->meta.name, col.table)) {
                int c = st.tables[t]->meta.findColumn(col.name);
                if (c == -1) {
                    throw runtime_error("Unknown column '" + col.table + "." + col.name + "'");
                }
                col.t = t;
                col.c = c;
                return;
            }
        }
        throw runtime_error("Table '" + col.table + "' is not in FROM");
    }

    // 没写表名：在所有表里找，必须正好找到一个
    int found = 0;
    for (int t = 0; t < (int)st.tables.size(); t++) {
        int c = st.tables[t]->meta.findColumn(col.name);
        if (c != -1) {
            found++;
            col.t = t;
            col.c = c;
        }
    }
    if (found == 0) {
        throw runtime_error("Unknown column '" + col.name + "'");
    }
    if (found > 1) {
        throw runtime_error("Column '" + col.name + "' is ambiguous");
    }
}

static bool isNumber(DataType t)
{
    return t == TYPE_INT || t == TYPE_FLOAT;
}

// 数字只能和数字比，字符串只能和字符串比
static void checkComparable(const Column& col, const Value& v)
{
    if (v.isNull) {
        return;
    }
    if (isNumber(col.type) != isNumber(v.type)) {
        throw runtime_error("Type mismatch: column '" + col.name + "' is " + typeName(col.type, col.size));
    }
}

void Executor::bindSelect(SelectState& st)
{
    SelectStmt& q = *st.q;
    for (const string& name : q.tables) {
        Table* t = catalog.getTable(name);
        for (Table* other : st.tables) {
            if (other == t) {
                throw runtime_error("Not unique table: '" + name + "'");
            }
        }
        st.tables.push_back(t);
    }

    for (SelectItem& item : q.items) {
        if (item.aggregate) {
            st.isAgg = true;
        }
        if (!item.star && !item.countStar) {
            bindColumn(st, item.col);
        }
    }
    for (ColumnRef& col : q.groupBy) {
        bindColumn(st, col);
        st.isAgg = true;
    }
    for (OrderItem& o : q.orderBy) {
        bindColumn(st, o.col);
        if (!o.question.empty()) {
            if (st.isAgg || st.tables[o.col.t]->meta.columns[o.col.c].type != TYPE_VARCHAR) {
                throw runtime_error("Semantic ordering needs a VARCHAR column without aggregation");
            }
        }
    }

    for (Condition& c : q.where) {
        bindColumn(st, c.left);
        const Column& leftCol = st.tables[c.left.t]->meta.columns[c.left.c];

        // 子查询和外面没有关系，先执行一遍，结果变成常量
        if (c.sub != nullptr) {
            if (st.planning) {
                explain(*c.sub);
                continue;
            }
            QueryResult sub = runSelect(*c.sub);
            if (sub.header.size() != 1) {
                throw runtime_error("Subquery must return exactly one column");
            }
            vector<Value> values;
            for (const Row& r : sub.rows) {
                values.push_back(r[0]);
            }

            if (c.op == OP_IN_SELECT) {
                c.op = OP_IN_LIST;
                c.list = values;
            } else if (values.size() == 1) {
                c.op = c.subOp;            // a = (SELECT ...) 变成 a = 常量
                c.rightValue = values[0];
            } else {
                c.op = OP_IN_LIST;         // 子查询不是正好一行：条件一定不成立
                c.list.clear();
            }
            c.sub = nullptr;
        }

        if (c.rightIsColumn) {
            bindColumn(st, c.rightCol);
            const Column& rightCol = st.tables[c.rightCol.t]->meta.columns[c.rightCol.c];
            if (isNumber(leftCol.type) != isNumber(rightCol.type)) {
                throw runtime_error("Type mismatch: cannot compare '" + leftCol.name + "' with '" + rightCol.name + "'");
            }
        } else if (c.op == OP_LIKE) {
            if (isNumber(leftCol.type)) {
                throw runtime_error("Type mismatch: LIKE needs a string column, but '" + leftCol.name + "' is not");
            }
        } else if (c.op == OP_IN_LIST) {
            for (const Value& v : c.list) {
                checkComparable(leftCol, v);
            }
        } else if (c.op != OP_IS_NULL && c.op != OP_NOT_NULL) {
            checkComparable(leftCol, c.rightValue);
        }

        // 这个条件用到的最后一张表
        int depth = c.left.t;
        if (c.rightIsColumn) {
            depth = max(depth, c.rightCol.t);
        }
        st.condDepth.push_back(depth);
    }

    st.rows.resize(st.tables.size());
    // 计划阶段没有外表记录，只用列类型判断连接能否走索引。
    if (st.planning) {
        for (int i = 0; i < (int)st.tables.size(); i++) {
            for (const Column& col : st.tables[i]->meta.columns) {
                st.rows[i].push_back(col.type == TYPE_INT ? makeInt(0) : makeNull(col.type));
            }
        }
    }
    st.rids.resize(st.tables.size());
}

// ======================= 2. 判断条件 =======================

// LIKE：% 匹配任意多个字符，_ 匹配一个字符
static bool likeMatch(const string& s, const string& p, int i, int j)
{
    if (j == (int)p.size()) {
        return i == (int)s.size();
    }
    if (p[j] == '%') {
        for (int k = i; k <= (int)s.size(); k++) {
            if (likeMatch(s, p, k, j + 1)) {
                return true;
            }
        }
        return false;
    }
    if (i < (int)s.size() && (p[j] == '_' || p[j] == s[i])) {
        return likeMatch(s, p, i + 1, j + 1);
    }
    return false;
}

static const Value& valueOf(SelectState& st, const ColumnRef& col)
{
    return st.rows[col.t][col.c];
}

static bool checkCondition(SelectState& st, const Condition& c)
{
    const Value& a = valueOf(st, c.left);
    if (c.op == OP_IS_NULL) {
        return a.isNull;
    }
    if (c.op == OP_NOT_NULL) {
        return !a.isNull;
    }
    if (a.isNull) {
        return false;   // NULL 和任何值比较都不成立
    }

    if (c.op == OP_LIKE) {
        return likeMatch(a.s, c.rightValue.s, 0, 0);
    }
    if (c.op == OP_IN_LIST) {
        for (const Value& v : c.list) {
            if (!v.isNull && compareValue(a, v) == 0) {
                return true;
            }
        }
        return false;
    }

    const Value& b = c.rightIsColumn ? valueOf(st, c.rightCol) : c.rightValue;
    if (b.isNull) {
        return false;
    }
    int r = compareValue(a, b);
    switch (c.op) {
    case OP_EQ: return r == 0;
    case OP_NE: return r != 0;
    case OP_LT: return r < 0;
    case OP_LE: return r <= 0;
    case OP_GT: return r > 0;
    case OP_GE: return r >= 0;
    default: return false;
    }
}

// 第 depth 张表刚取到一行：把"最后一张表就是它"的条件都判断一下
static bool rowPasses(SelectState& st, int depth)
{
    for (int i = 0; i < (int)st.q->where.size(); i++) {
        if (st.condDepth[i] == depth && !checkCondition(st, st.q->where[i])) {
            return false;
        }
    }
    return true;
}

// ======================= 3. 选索引 =======================

// 条件 c 是不是 "第 depth 张表的第 colNo 列 op 一个已知的整数"？
// 已知的整数可以是常量，也可以是前面已经取到行的表里的列（连接条件）。
// 如果本表的列写在右边（a.x < b.y 里的 b.y），就把比较符反过来。
static bool getBound(SelectState& st, const Condition& c, int depth, int colNo, CondOp& op, long long& v)
{
    if (c.op != OP_EQ && c.op != OP_LT && c.op != OP_LE && c.op != OP_GT && c.op != OP_GE) {
        return false;
    }

    const Value* other = nullptr;
    op = c.op;
    if (c.left.t == depth && c.left.c == colNo) {
        if (!c.rightIsColumn) {
            other = &c.rightValue;
        } else if (c.rightCol.t < depth) {
            other = &valueOf(st, c.rightCol);
        }
    }
    else if (c.rightIsColumn && c.rightCol.t == depth && c.rightCol.c == colNo && c.left.t < depth) {
        other = &valueOf(st, c.left);
        if (op == OP_LT) op = OP_GT;
        else if (op == OP_LE) op = OP_GE;
        else if (op == OP_GT) op = OP_LT;
        else if (op == OP_GE) op = OP_LE;
    }

    if (other == nullptr || other->isNull || other->type != TYPE_INT) {
        return false;
    }
    v = other->i;
    return true;
}

// 规则很简单：
//   先找一个"每一列都有等值条件"的索引，用等值查找；
//   没有的话，再找一个单列索引上有范围条件的，用范围查找；
//   都没有就返回 false，外面去全表扫描。
static bool useIndex(SelectState& st, int depth, vector<RID>& rids, string* plan = nullptr)
{
    Table* t = st.tables[depth];
    const vector<Condition>& where = st.q->where;

    for (int i = 0; i < (int)t->meta.indexes.size(); i++) {
        const vector<string>& cols = t->meta.indexes[i].columns;
        Key key;
        key.n = cols.size();
        bool ok = true;
        for (int j = 0; j < key.n && ok; j++) {
            int colNo = t->meta.findColumn(cols[j]);
            bool found = false;
            for (const Condition& c : where) {
                CondOp op;
                long long v;
                if (getBound(st, c, depth, colNo, op, v) && op == OP_EQ) {
                    key.v[j] = v;
                    found = true;
                    break;
                }
            }
            if (!found) {
                ok = false;
            }
        }
        if (ok) {
            if (plan) {
                *plan = "IndexSeek " + t->meta.name + " using " + t->meta.indexes[i].name;
            } else {
                rids = t->lookup(i, key);
            }
            return true;
        }
    }

    for (int i = 0; i < (int)t->meta.indexes.size(); i++) {
        if (t->meta.indexes[i].columns.size() != 1) {
            continue;
        }
        int colNo = t->meta.findColumn(t->meta.indexes[i].columns[0]);
        long long low = LLONG_MIN;
        long long high = LLONG_MAX;
        bool found = false;
        for (const Condition& c : where) {
            CondOp op;
            long long v;
            if (!getBound(st, c, depth, colNo, op, v)) {
                continue;
            }
            found = true;
            // 整数的 x > 5 就是 x >= 6，所以全都换成闭区间 [low, high]
            if (op == OP_EQ) {
                low = max(low, v);
                high = min(high, v);
            } else if (op == OP_GT) {
                low = max(low, v + 1);
            } else if (op == OP_GE) {
                low = max(low, v);
            } else if (op == OP_LT) {
                high = min(high, v - 1);
            } else if (op == OP_LE) {
                high = min(high, v);
            }
        }
        if (found) {
            if (plan) {
                *plan = "IndexRange " + t->meta.name + " using " + t->meta.indexes[i].name;
            } else {
                rids = t->lookupRange(i, low, high);
            }
            return true;
        }
    }
    return false;
}

// ======================= 4. 枚举 =======================

static void emitRow(SelectState& st);

static void enumerate(SelectState& st, int depth)
{
    if (depth == (int)st.tables.size()) {
        emitRow(st);
        return;
    }

    Table* t = st.tables[depth];
    vector<RID> rids;
    if (useIndex(st, depth, rids)) {
        for (RID rid : rids) {
            if (!t->getRow(rid, st.rows[depth])) {
                continue;
            }
            st.rids[depth] = rid;
            if (rowPasses(st, depth)) {
                enumerate(st, depth + 1);
            }
        }
    }
    else {
        // 全表扫描，一页一页地读
        vector<RID> pageRids;
        vector<Row> pageRows;
        for (int p = 0; p < t->pageCount(); p++) {
            t->readPage(p, pageRids, pageRows);
            for (int i = 0; i < (int)pageRows.size(); i++) {
                st.rows[depth] = pageRows[i];
                st.rids[depth] = pageRids[i];
                if (rowPasses(st, depth)) {
                    enumerate(st, depth + 1);
                }
            }
        }
    }
}

// ======================= 5. 输出 / 聚合 =======================

static void emitRow(SelectState& st)
{
    SelectStmt& q = *st.q;
    if (st.onlyRids) {
        st.matched.push_back(st.rids[0]);
        return;
    }

    Row orderKey;
    for (const OrderItem& o : q.orderBy) {
        orderKey.push_back(valueOf(st, o.col));
    }

    if (!st.isAgg) {
        Row out;
        for (const SelectItem& item : q.items) {
            if (item.star) {
                for (const Row& r : st.rows) {
                    out.insert(out.end(), r.begin(), r.end());
                }
            } else {
                out.push_back(valueOf(st, item.col));
            }
        }
        st.outRows.push_back(out);
        st.outKeys.push_back(orderKey);
        return;
    }

    // 聚合：先看这一行属于哪个组（用 GROUP BY 列的值拼成一个字符串当组名）
    string groupName;
    for (const ColumnRef& col : q.groupBy) {
        const Value& v = valueOf(st, col);
        if (v.isNull) {
            groupName += "N|";
        } else {
            groupName += "V" + valueToString(v) + "|";
        }
    }

    Group& g = st.groups[groupName];
    if (!g.started) {
        g.started = true;
        g.aggs.resize(q.items.size());
        g.first.resize(q.items.size());
        for (int i = 0; i < (int)q.items.size(); i++) {
            if (!q.items[i].aggregate && !q.items[i].star) {
                g.first[i] = valueOf(st, q.items[i].col);
            }
        }
        g.orderKey = orderKey;
    }

    for (int i = 0; i < (int)q.items.size(); i++) {
        const SelectItem& item = q.items[i];
        if (!item.aggregate) {
            continue;
        }
        AggState& a = g.aggs[i];
        if (item.countStar) {
            a.count++;
            continue;
        }

        const Value& v = valueOf(st, item.col);
        if (v.isNull) {
            continue;   // 聚合函数忽略 NULL
        }
        a.count++;
        if (v.type == TYPE_INT) {
            a.intSum += v.i;
            a.floatSum += v.i;
        } else if (v.type == TYPE_FLOAT) {
            a.floatSum += v.f;
        }

        if (!a.hasBest) {
            a.best = v;
            a.hasBest = true;
        } else {
            int c = compareValue(v, a.best);
            if ((item.func == "MIN" && c < 0) || (item.func == "MAX" && c > 0)) {
                a.best = v;
            }
        }
    }
}

static Value finishAggregate(SelectState& st, const SelectItem& item, const AggState& a)
{
    if (item.func == "COUNT") {
        return makeInt(a.count);
    }

    DataType type = st.tables[item.col.t]->meta.columns[item.col.c].type;
    if (a.count == 0) {
        return makeNull(type);
    }
    if (item.func == "SUM") {
        if (type == TYPE_INT) {
            return makeInt(a.intSum);
        }
        return makeFloat(a.floatSum);
    }
    if (item.func == "AVG") {
        return makeFloat(a.floatSum / a.count);
    }
    return a.best;   // MIN / MAX
}

void semanticScores(vector<Row>& keys, int column, const string& question);

static QueryResult makeResult(SelectState& st)
{
    SelectStmt& q = *st.q;
    QueryResult r;

    // 表头：SELECT * 的时候，多表要写成 表名.列名
    for (const SelectItem& item : q.items) {
        if (!item.star) {
            r.header.push_back(item.title);
            continue;
        }
        for (Table* t : st.tables) {
            for (const Column& col : t->meta.columns) {
                if (st.tables.size() == 1) {
                    r.header.push_back(col.name);
                } else {
                    r.header.push_back(t->meta.name + "." + col.name);
                }
            }
        }
    }

    vector<Row> rows;
    vector<Row> keys;
    if (!st.isAgg) {
        rows.swap(st.outRows);
        keys.swap(st.outKeys);
    } else {
        // 没有 GROUP BY 时，即使一行都没有也要输出一行（比如 COUNT(*) 是 0）
        if (q.groupBy.empty() && st.groups.empty()) {
            Group& g = st.groups[""];
            g.aggs.resize(q.items.size());
            g.first.assign(q.items.size(), makeNull(TYPE_INT));
        }
        for (auto& p : st.groups) {
            Group& g = p.second;
            Row out;
            for (int i = 0; i < (int)q.items.size(); i++) {
                if (q.items[i].aggregate) {
                    out.push_back(finishAggregate(st, q.items[i], g.aggs[i]));
                } else {
                    out.push_back(g.first[i]);
                }
            }
            rows.push_back(out);
            keys.push_back(g.orderKey);
        }
    }

    for (int k = 0; k < (int)q.orderBy.size(); k++) {
        if (!q.orderBy[k].question.empty()) {
            semanticScores(keys, k, q.orderBy[k].question);
        }
    }

    // ORDER BY：对下标排序，稳定排序保证相等的行保持原来的顺序
    vector<int> order;
    for (int i = 0; i < (int)rows.size(); i++) {
        order.push_back(i);
    }
    if (!q.orderBy.empty()) {
        stable_sort(order.begin(), order.end(), [&](int x, int y) {
            for (int k = 0; k < (int)q.orderBy.size(); k++) {
                int c = compareValue(keys[x][k], keys[y][k]);
                if (c != 0) {
                    return q.orderBy[k].desc ? c > 0 : c < 0;
                }
            }
            return false;
        });
    }

    // OFFSET / LIMIT
    for (int i = q.offset; i < (int)order.size(); i++) {
        if (q.limit >= 0 && (long long)r.rows.size() >= q.limit) {
            break;
        }
        r.rows.push_back(rows[order[i]]);
    }
    return r;
}

// ======================= 查询入口 =======================

QueryResult Executor::explain(SelectStmt q)
{
    SelectState st;
    st.q = &q;
    st.planning = true;
    bindSelect(st);

    QueryResult result;
    result.header = {"plan"};
    vector<RID> unused;
    for (int i = 0; i < (int)q.tables.size(); i++) {
        string plan = "Scan " + q.tables[i];
        useIndex(st, i, unused, &plan);
        result.rows.push_back({makeString(plan)});
    }
    for (const OrderItem& item : q.orderBy) {
        if (!item.question.empty()) {
            result.rows.push_back({makeString("Semantic sort " + item.col.name)});
        }
    }
    return result;
}

QueryResult Executor::runSelect(SelectStmt q)
{
    SelectState st;
    st.q = &q;
    bindSelect(st);
    enumerate(st, 0);
    return makeResult(st);
}

// DELETE / UPDATE 用：找出表 t 里满足 where 的所有行
vector<RID> Executor::matchRows(Table* t, const vector<Condition>& where)
{
    SelectStmt q;
    q.tables.push_back(t->meta.name);
    q.where = where;

    SelectState st;
    st.q = &q;
    st.onlyRids = true;
    bindSelect(st);
    enumerate(st, 0);
    return st.matched;
}
