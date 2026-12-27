#pragma once

#include "common/value.h"
#include "system/meta.h"

#include <string>
#include <vector>

// ---------------- 词法分析的结果：一个个单词 ----------------

enum TokenType { TK_WORD, TK_NUMBER, TK_STRING, TK_SYMBOL, TK_END };

struct Token {
    TokenType type;
    std::string text;
};

std::vector<Token> splitTokens(const std::string& sql);

// ---------------- 语法分析的结果：语句 ----------------

struct ColumnRef {
    std::string table;   // 可以不写表名
    std::string name;
    // 绑定以后填：是 FROM 里第几张表的第几列
    int t = -1;
    int c = -1;
};

struct SelectStmt;

enum CondOp {
    OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE,
    OP_LIKE,
    OP_IS_NULL, OP_NOT_NULL,
    OP_IN_LIST,      // a IN (1, 2, 3)
    OP_IN_SELECT,    // a IN (SELECT ...)
    OP_CMP_SELECT    // a = (SELECT ...)，比较符存在 subOp 里
};

// WHERE 里的一个条件（条件之间都是 AND）
struct Condition {
    ColumnRef left;
    CondOp op = OP_EQ;
    bool rightIsColumn = false;
    ColumnRef rightCol;
    Value rightValue;
    std::vector<Value> list;
    SelectStmt* sub = nullptr;
    CondOp subOp = OP_EQ;
};

struct SelectItem {
    bool star = false;
    bool aggregate = false;
    std::string func;     // COUNT / SUM / AVG / MIN / MAX
    bool countStar = false;
    ColumnRef col;
    std::string title;    // 输出表头
};

struct OrderItem {
    ColumnRef col;
    bool desc = false;
    std::string question;
};

struct SelectStmt {
    std::vector<SelectItem> items;
    std::vector<std::string> tables;
    std::vector<Condition> where;
    std::vector<ColumnRef> groupBy;
    std::vector<OrderItem> orderBy;
    long long limit = -1;     // -1 表示没写 LIMIT
    long long offset = 0;
};

enum StmtType {
    ST_CREATE_DB, ST_DROP_DB, ST_SHOW_DBS, ST_USE_DB,
    ST_SHOW_TABLES, ST_SHOW_INDEXES,
    ST_CREATE_TABLE, ST_DROP_TABLE, ST_DESC,
    ST_LOAD, ST_INSERT, ST_DELETE, ST_UPDATE, ST_SELECT, ST_EXPLAIN,
    ST_ADD_INDEX, ST_DROP_INDEX,
    ST_ADD_PRIMARY, ST_DROP_PRIMARY,
    ST_ADD_FOREIGN, ST_DROP_FOREIGN,
    ST_ADD_UNIQUE,
    ST_EMPTY
};

// 一条语句。不同语句用到的字段不一样，没用到的就空着。
struct Statement {
    StmtType type = ST_EMPTY;
    std::string name;                 // 数据库名 / 表名
    std::string indexName;            // 索引名 / 约束名
    std::vector<std::string> columns; // ALTER 里的列

    TableMeta create;                 // CREATE TABLE
    std::vector<IndexMeta> uniques;   // CREATE TABLE 里的 UNIQUE
    ForeignKey fk;                    // ADD FOREIGN KEY
    std::string file;                 // LOAD DATA

    std::vector<Row> values;          // INSERT
    std::vector<std::pair<std::string, Value>> sets;   // UPDATE ... SET
    std::vector<Condition> where;     // DELETE / UPDATE
    SelectStmt* select = nullptr;     // SELECT
};

// 递归下降：每种语法成分一个函数，看下一个单词决定怎么走
class Parser {
public:
    Parser(const std::string& sql);
    Statement parse();

private:
    std::vector<Token> tokens;
    int pos = 0;

    const Token& peek();
    bool isWord(const std::string& w);
    bool acceptWord(const std::string& w);
    void expectWord(const std::string& w);
    bool acceptSymbol(const std::string& s);
    void expectSymbol(const std::string& s);
    std::string identifier();
    std::vector<std::string> identifierList();   // ( a, b, c )
    Value value();
    ColumnRef column();
    [[noreturn]] void error();

    void parseCreateTable(Statement& s);
    void parseAlter(Statement& s);
    ForeignKey parseForeignKey(const std::string& name);
    SelectStmt* parseSelect();
    std::vector<Condition> parseWhere();
    Condition parseCondition();
};
