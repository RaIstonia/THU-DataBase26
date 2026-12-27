#pragma once

#include "common/value.h"
#include "parser/parser.h"
#include "system/catalog.h"

#include <string>
#include <vector>

struct SelectState;   // 在 select.cpp 里定义

// 查询处理：拿到解析好的语句，调用下面的 Catalog / Table 把它做完。
// 出错一律抛异常（runtime_error），由 main 统一打印。
//
// executor.cpp  —— 分发语句；INSERT / DELETE / UPDATE / LOAD 和约束检查
// select.cpp    —— SELECT（也帮 DELETE / UPDATE 找出要改哪些行）
class Executor {
public:
    Executor(Catalog& c);

    QueryResult execute(Statement& s);
    QueryResult loadFile(const std::string& file, const std::string& table);

private:
    Catalog& catalog;

    // ---- executor.cpp ----
    QueryResult insertRows(Statement& s);
    QueryResult deleteRows(Statement& s);
    QueryResult updateRows(Statement& s);

    void checkRow(Table* t, const Row& row, RID* self);
    void deleteWithCascade(Table* t, RID rid, const Row& row);

    // 子表里引用了 parent 某一行的那些行
    struct ChildRows {
        Table* child;
        ForeignKey fk;
        std::vector<RID> rids;
    };
    std::vector<ChildRows> findChildRows(Table* parent, const Row& row);

    // ---- select.cpp ----
    QueryResult explain(SelectStmt q);
    QueryResult runSelect(SelectStmt q);
    std::vector<RID> matchRows(Table* t, const std::vector<Condition>& where);
    void bindSelect(SelectState& st);
};
