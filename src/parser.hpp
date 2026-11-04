#pragma once
#include "common.hpp"

namespace tinydb {

struct Token {
    enum Kind { Word, Number, String, Symbol, End } kind = End;
    std::string text;
};

std::vector<Token> lexSQL(const std::string& sql);

struct ColumnRef {
    std::string table;
    std::string name;
};

struct Expr {
    enum Kind { Column, Literal } kind = Literal;
    ColumnRef col;
    Value value;
};

struct SelectStmt;

struct Condition {
    enum Op { EQ, NE, LT, LE, GT, GE, LIKE, IS_NULL, IS_NOT_NULL, IN_LIST, IN_SELECT, CMP_SELECT } op = EQ;
    ColumnRef lhs;
    Expr rhs;
    std::vector<Value> list;
    SelectStmt* subquery = nullptr;
    Op sub_op = EQ;
};

struct Selector {
    enum Kind { Star, Column, Aggregate } kind = Column;
    ColumnRef col;
    std::string func;
    std::string alias;
    std::string header;
};

struct SelectStmt {
    std::vector<Selector> selectors;
    std::vector<std::string> tables;
    std::vector<Condition> where;
    std::vector<ColumnRef> group_by;
    std::vector<std::pair<ColumnRef, bool>> order_by;
    int has_limit = 0;
    int has_offset = 0;
    size_t limit_num = 0;
    size_t offset_num = 0;
};

struct InsertStmt {
    std::string table;
    std::vector<std::vector<Value>> rows;
};

struct DeleteStmt {
    std::string table;
    std::vector<Condition> where;
};

struct UpdateStmt {
    std::string table;
    std::vector<std::pair<std::string, Value>> set;
    std::vector<Condition> where;
};

struct CreateTableStmt {
    std::string table;
    TableMeta meta;
    std::vector<std::pair<std::string, std::vector<std::string>>> uniques;
};

struct AlterStmt {
    enum Kind { AddIndex, DropIndex, AddPK, DropPK, AddFK, DropFK, AddUnique } kind = AddIndex;
    std::string table, name;
    std::vector<std::string> columns;
    ForeignKey fk;
};

struct LoadStmt {
    std::string file, table;
};

struct Statement {
    enum Kind {
        CreateDB, DropDB, ShowDBs, UseDB, ShowTables, CreateTable, DropTable, DescTable,
        Load, Alter, Insert, Delete, Update, Select, Explain, CreateIndex, DropIndex, Unknown
    } kind = Unknown;
    std::string name;
    CreateTableStmt create_table;
    AlterStmt alter;
    LoadStmt load;
    InsertStmt insert;
    DeleteStmt del;
    UpdateStmt update;
    SelectStmt* select = nullptr;
};

class Parser {
public:
    Parser(const std::string& sql) { t_ = lexSQL(sql); }
    Statement parse();

private:
    std::vector<Token> t_;
    size_t p_ = 0;

    const Token& cur() const { return t_[p_]; }
    bool end() const { return cur().kind == Token::End || cur().text == ";"; }
    bool kw(const std::string& s) const;
    bool sym(const std::string& s) const;
    bool accept(const std::string& s);
    bool acceptSym(const std::string& s);
    void need(const std::string& s);
    void needSym(const std::string& s);
    std::string ident();
    Value literal(DataType hint = DataType::Int, bool use_hint = false);
    ColumnRef columnRef();
    std::vector<std::string> identList();
    std::vector<Condition> whereList();
    Condition condition();
    SelectStmt* parseSelect();
    CreateTableStmt parseCreateTable();
    AlterStmt parseAlter();
    ForeignKey parseForeignTail(std::string name = "");
};

}
