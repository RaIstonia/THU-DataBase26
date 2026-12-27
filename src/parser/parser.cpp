#include "parser/parser.h"

#include <cctype>
#include <stdexcept>

using namespace std;

// ======================= 词法分析 =======================
// 把一行 SQL 切成单词：关键字/名字、数字、字符串、符号

vector<Token> splitTokens(const string& s)
{
    vector<Token> tokens;
    int i = 0;
    int n = s.size();
    while (i < n) {
        char c = s[i];
        if (isspace((unsigned char)c)) {
            i++;
            continue;
        }
        // -- 后面是注释
        if (c == '-' && i + 1 < n && s[i + 1] == '-') {
            break;
        }

        Token tk;
        if (c == '\'' || c == '"') {
            // 字符串
            char quote = c;
            i++;
            string text;
            while (i < n && s[i] != quote) {
                if (s[i] == '\\' && i + 1 < n) {
                    i++;
                }
                text += s[i];
                i++;
            }
            i++;   // 跳过右引号
            tk.type = TK_STRING;
            tk.text = text;
        }
        else if (isalpha((unsigned char)c) || c == '_') {
            int j = i;
            while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '_' || s[j] == '$')) {
                j++;
            }
            tk.type = TK_WORD;
            tk.text = s.substr(i, j - i);
            i = j;
        }
        else if (isdigit((unsigned char)c) || ((c == '-' || c == '+') && i + 1 < n && isdigit((unsigned char)s[i + 1]))) {
            // 数字，可以带正负号和小数点
            int j = i + 1;
            while (j < n && (isdigit((unsigned char)s[j]) || s[j] == '.')) {
                j++;
            }
            tk.type = TK_NUMBER;
            tk.text = s.substr(i, j - i);
            i = j;
        }
        else {
            string two = s.substr(i, 2);
            if (two == "<=" || two == ">=" || two == "!=" || two == "<>") {
                tk.text = two;
                i += 2;
            } else {
                tk.text = string(1, c);
                i++;
            }
            tk.type = TK_SYMBOL;
        }
        tokens.push_back(tk);
    }

    Token end;
    end.type = TK_END;
    end.text = "";
    tokens.push_back(end);
    return tokens;
}

// ======================= 一些小工具 =======================

Parser::Parser(const string& sql)
{
    tokens = splitTokens(sql);
}

const Token& Parser::peek()
{
    return tokens[pos];
}

void Parser::error()
{
    if (peek().type == TK_END) {
        throw runtime_error("Syntax error: unexpected end of statement");
    }
    throw runtime_error("Syntax error near '" + peek().text + "'");
}

bool Parser::isWord(const string& w)
{
    return peek().type == TK_WORD && toUpper(peek().text) == w;
}

bool Parser::acceptWord(const string& w)
{
    if (isWord(w)) {
        pos++;
        return true;
    }
    return false;
}

void Parser::expectWord(const string& w)
{
    if (!acceptWord(w)) {
        error();
    }
}

bool Parser::acceptSymbol(const string& s)
{
    if (peek().type == TK_SYMBOL && peek().text == s) {
        pos++;
        return true;
    }
    return false;
}

void Parser::expectSymbol(const string& s)
{
    if (!acceptSymbol(s)) {
        error();
    }
}

string Parser::identifier()
{
    if (peek().type != TK_WORD) {
        error();
    }
    return tokens[pos++].text;
}

vector<string> Parser::identifierList()
{
    vector<string> names;
    expectSymbol("(");
    names.push_back(identifier());
    while (acceptSymbol(",")) {
        names.push_back(identifier());
    }
    expectSymbol(")");
    return names;
}

Value Parser::value()
{
    if (acceptWord("NULL")) {
        return makeNull(TYPE_VARCHAR);
    }
    if (peek().type == TK_STRING) {
        return makeString(tokens[pos++].text);
    }
    if (peek().type == TK_NUMBER) {
        string text = tokens[pos++].text;
        if (text.find('.') != string::npos) {
            return makeFloat(stod(text));
        }
        return makeInt(stoll(text));
    }
    error();
}

ColumnRef Parser::column()
{
    ColumnRef c;
    c.name = identifier();
    if (acceptSymbol(".")) {
        c.table = c.name;
        c.name = identifier();
    }
    return c;
}

// ======================= 语句 =======================

Statement Parser::parse()
{
    Statement s;

    if (acceptWord("CREATE")) {
        if (acceptWord("DATABASE")) {
            s.type = ST_CREATE_DB;
            s.name = identifier();
        } else if (acceptWord("TABLE")) {
            s.type = ST_CREATE_TABLE;
            parseCreateTable(s);
        } else {
            error();
        }
    }
    else if (acceptWord("DROP")) {
        if (acceptWord("DATABASE")) {
            s.type = ST_DROP_DB;
        } else if (acceptWord("TABLE")) {
            s.type = ST_DROP_TABLE;
        } else {
            error();
        }
        s.name = identifier();
    }
    else if (acceptWord("SHOW")) {
        if (acceptWord("DATABASES")) {
            s.type = ST_SHOW_DBS;
        } else if (acceptWord("TABLES")) {
            s.type = ST_SHOW_TABLES;
        } else if (acceptWord("INDEXES")) {
            s.type = ST_SHOW_INDEXES;
        } else {
            error();
        }
    }
    else if (acceptWord("USE")) {
        s.type = ST_USE_DB;
        s.name = identifier();
    }
    else if (acceptWord("DESC")) {
        s.type = ST_DESC;
        s.name = identifier();
    }
    else if (acceptWord("LOAD")) {
        // LOAD DATA INFILE 'xxx.csv' INTO TABLE t FIELDS TERMINATED BY ','
        s.type = ST_LOAD;
        expectWord("DATA");
        expectWord("INFILE");
        if (peek().type != TK_STRING) {
            error();
        }
        s.file = tokens[pos++].text;
        expectWord("INTO");
        expectWord("TABLE");
        s.name = identifier();
        if (acceptWord("FIELDS")) {
            expectWord("TERMINATED");
            expectWord("BY");
            pos++;   // 分隔符，默认就是逗号
        }
    }
    else if (acceptWord("INSERT")) {
        s.type = ST_INSERT;
        expectWord("INTO");
        s.name = identifier();
        expectWord("VALUES");
        do {
            Row row;
            expectSymbol("(");
            row.push_back(value());
            while (acceptSymbol(",")) {
                row.push_back(value());
            }
            expectSymbol(")");
            s.values.push_back(row);
        } while (acceptSymbol(","));
    }
    else if (acceptWord("DELETE")) {
        s.type = ST_DELETE;
        expectWord("FROM");
        s.name = identifier();
        if (acceptWord("WHERE")) {
            s.where = parseWhere();
        }
    }
    else if (acceptWord("UPDATE")) {
        s.type = ST_UPDATE;
        s.name = identifier();
        expectWord("SET");
        do {
            string col = identifier();
            expectSymbol("=");
            s.sets.push_back(make_pair(col, value()));
        } while (acceptSymbol(","));
        if (acceptWord("WHERE")) {
            s.where = parseWhere();
        }
    }
    else if (acceptWord("EXPLAIN")) {
        s.type = ST_EXPLAIN;
        s.select = parseSelect();
    }
    else if (isWord("SELECT")) {
        s.type = ST_SELECT;
        s.select = parseSelect();
    }
    else if (acceptWord("ALTER")) {
        expectWord("TABLE");
        s.name = identifier();
        parseAlter(s);
    }
    else if (peek().type != TK_END && !(peek().type == TK_SYMBOL && peek().text == ";")) {
        error();
    }

    // 语句后面只能是分号或者结束
    acceptSymbol(";");
    if (peek().type != TK_END) {
        error();
    }
    return s;
}

void Parser::parseCreateTable(Statement& s)
{
    s.create.name = identifier();
    expectSymbol("(");
    do {
        if (acceptWord("PRIMARY")) {
            expectWord("KEY");
            if (peek().type == TK_WORD) {
                s.create.primaryName = identifier();
            }
            s.create.primaryKey = identifierList();
        }
        else if (acceptWord("FOREIGN")) {
            s.create.foreignKeys.push_back(parseForeignKey(""));
        }
        else if (acceptWord("UNIQUE")) {
            IndexMeta idx;
            idx.kind = INDEX_UNIQUE;
            if (peek().type == TK_WORD) {
                idx.name = identifier();
            }
            idx.columns = identifierList();
            s.uniques.push_back(idx);
        }
        else {
            // 普通的列：名字 类型 [NOT NULL] [DEFAULT 值]
            Column col;
            col.name = identifier();
            if (acceptWord("INT")) {
                col.type = TYPE_INT;
            } else if (acceptWord("FLOAT")) {
                col.type = TYPE_FLOAT;
            } else if (acceptWord("DATE")) {
                col.type = TYPE_DATE;
            } else if (acceptWord("VARCHAR")) {
                col.type = TYPE_VARCHAR;
                expectSymbol("(");
                if (peek().type != TK_NUMBER) {
                    error();
                }
                col.size = stoi(tokens[pos++].text);
                expectSymbol(")");
            } else {
                error();
            }

            if (acceptWord("NOT")) {
                expectWord("NULL");
                col.notNull = true;
            }
            if (acceptWord("DEFAULT")) {
                col.hasDefault = true;
                col.defaultValue = value();
            }
            s.create.columns.push_back(col);
        }
    } while (acceptSymbol(","));
    expectSymbol(")");
}

// FOREIGN 已经读掉了，这里从 KEY 开始
ForeignKey Parser::parseForeignKey(const string& name)
{
    ForeignKey fk;
    fk.name = name;
    expectWord("KEY");
    if (peek().type == TK_WORD) {
        fk.name = identifier();
    }
    fk.columns = identifierList();
    expectWord("REFERENCES");
    fk.refTable = identifier();
    fk.refColumns = identifierList();

    // 级联：ON DELETE CASCADE / ON UPDATE CASCADE
    while (acceptWord("ON")) {
        if (acceptWord("DELETE")) {
            expectWord("CASCADE");
            fk.onDeleteCascade = true;
        } else if (acceptWord("UPDATE")) {
            expectWord("CASCADE");
            fk.onUpdateCascade = true;
        } else {
            error();
        }
    }
    return fk;
}

void Parser::parseAlter(Statement& s)
{
    if (acceptWord("ADD")) {
        if (acceptWord("INDEX")) {
            s.type = ST_ADD_INDEX;
            if (peek().type == TK_WORD) {
                s.indexName = identifier();
            }
            s.columns = identifierList();
            return;
        }
        if (acceptWord("UNIQUE")) {
            s.type = ST_ADD_UNIQUE;
            if (peek().type == TK_WORD) {
                s.indexName = identifier();
            }
            s.columns = identifierList();
            return;
        }

        // ADD [CONSTRAINT [名字]] PRIMARY KEY / FOREIGN KEY
        if (acceptWord("CONSTRAINT")) {
            if (!isWord("PRIMARY") && !isWord("FOREIGN")) {
                s.indexName = identifier();
            }
        }
        if (acceptWord("PRIMARY")) {
            s.type = ST_ADD_PRIMARY;
            expectWord("KEY");
            s.columns = identifierList();
        } else if (acceptWord("FOREIGN")) {
            s.type = ST_ADD_FOREIGN;
            s.fk = parseForeignKey(s.indexName);
        } else {
            error();
        }
    }
    else if (acceptWord("DROP")) {
        if (acceptWord("INDEX")) {
            s.type = ST_DROP_INDEX;
            s.indexName = identifier();
        } else if (acceptWord("PRIMARY")) {
            s.type = ST_DROP_PRIMARY;
            expectWord("KEY");
            if (peek().type == TK_WORD) {
                s.indexName = identifier();
            }
        } else if (acceptWord("FOREIGN")) {
            s.type = ST_DROP_FOREIGN;
            expectWord("KEY");
            s.indexName = identifier();
        } else {
            error();
        }
    }
    else {
        error();
    }
}

SelectStmt* Parser::parseSelect()
{
    expectWord("SELECT");
    SelectStmt* q = new SelectStmt();

    // 选择的列
    if (acceptSymbol("*")) {
        SelectItem item;
        item.star = true;
        q->items.push_back(item);
    } else {
        do {
            SelectItem item;
            string w = toUpper(peek().text);
            bool isAgg = (w == "COUNT" || w == "SUM" || w == "AVG" || w == "MIN" || w == "MAX");
            if (peek().type == TK_WORD && isAgg && tokens[pos + 1].text == "(") {
                item.aggregate = true;
                item.func = w;
                pos++;
                expectSymbol("(");
                if (acceptSymbol("*")) {
                    item.countStar = true;
                    item.title = w + "(*)";
                } else {
                    item.col = column();
                    if (item.col.table == "") {
                        item.title = w + "(" + item.col.name + ")";
                    } else {
                        item.title = w + "(" + item.col.table + "." + item.col.name + ")";
                    }
                }
                expectSymbol(")");
            } else {
                item.col = column();
                if (item.col.table == "") {
                    item.title = item.col.name;
                } else {
                    item.title = item.col.table + "." + item.col.name;
                }
            }
            q->items.push_back(item);
        } while (acceptSymbol(","));
    }

    expectWord("FROM");
    q->tables.push_back(identifier());
    while (acceptSymbol(",")) {
        q->tables.push_back(identifier());
    }

    if (acceptWord("WHERE")) {
        q->where = parseWhere();
    }

    if (acceptWord("GROUP")) {
        expectWord("BY");
        q->groupBy.push_back(column());
        while (acceptSymbol(",")) {
            q->groupBy.push_back(column());
        }
    }

    if (acceptWord("ORDER")) {
        expectWord("BY");
        do {
            OrderItem o;
            if (isWord("SEMANTIC_SIMILARITY") && tokens[pos + 1].text == "(") {
                pos++;
                expectSymbol("(");
                o.col = column();
                expectSymbol(",");
                if (peek().type != TK_STRING || peek().text.empty()) {
                    error();
                }
                o.question = tokens[pos++].text;
                expectSymbol(")");
            } else {
                o.col = column();
            }
            if (acceptWord("DESC")) {
                o.desc = true;
            } else {
                acceptWord("ASC");
            }
            q->orderBy.push_back(o);
        } while (acceptSymbol(","));
    }

    if (acceptWord("LIMIT")) {
        if (peek().type != TK_NUMBER) {
            error();
        }
        q->limit = stoll(tokens[pos++].text);
        if (acceptWord("OFFSET")) {
            if (peek().type != TK_NUMBER) {
                error();
            }
            q->offset = stoll(tokens[pos++].text);
        }
    }
    return q;
}

vector<Condition> Parser::parseWhere()
{
    vector<Condition> conds;
    conds.push_back(parseCondition());
    while (acceptWord("AND")) {
        conds.push_back(parseCondition());
    }
    return conds;
}

Condition Parser::parseCondition()
{
    Condition c;
    c.left = column();

    if (acceptWord("IS")) {
        if (acceptWord("NOT")) {
            c.op = OP_NOT_NULL;
        } else {
            c.op = OP_IS_NULL;
        }
        expectWord("NULL");
        return c;
    }

    if (acceptWord("LIKE")) {
        c.op = OP_LIKE;
        if (peek().type != TK_STRING) {
            error();
        }
        c.rightValue = value();
        return c;
    }

    if (acceptWord("IN")) {
        expectSymbol("(");
        if (isWord("SELECT")) {
            c.op = OP_IN_SELECT;
            c.sub = parseSelect();
        } else {
            c.op = OP_IN_LIST;
            c.list.push_back(value());
            while (acceptSymbol(",")) {
                c.list.push_back(value());
            }
        }
        expectSymbol(")");
        return c;
    }

    // 比较运算符
    string op = peek().text;
    if (peek().type != TK_SYMBOL) {
        error();
    }
    if (op == "=") {
        c.op = OP_EQ;
    } else if (op == "<>" || op == "!=") {
        c.op = OP_NE;
    } else if (op == "<") {
        c.op = OP_LT;
    } else if (op == "<=") {
        c.op = OP_LE;
    } else if (op == ">") {
        c.op = OP_GT;
    } else if (op == ">=") {
        c.op = OP_GE;
    } else {
        error();
    }
    pos++;

    if (acceptSymbol("(")) {
        // a = (SELECT ...)
        c.subOp = c.op;
        c.op = OP_CMP_SELECT;
        c.sub = parseSelect();
        expectSymbol(")");
    } else if (peek().type == TK_WORD && !isWord("NULL")) {
        c.rightIsColumn = true;
        c.rightCol = column();
    } else {
        c.rightValue = value();
    }
    return c;
}
