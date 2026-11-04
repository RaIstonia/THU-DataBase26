#include "parser.hpp"
#include <cstdlib>

namespace tinydb {

std::vector<Token> lexSQL(const std::string& s)
{
    std::vector<Token> out;
    size_t i = 0;
    size_t n = s.size();
    while (i < n) {
        char c = s[i];
        if (std::isspace((unsigned char)c)) {
            i++;
            continue;
        }

        if (c == '-' && i + 1 < n && s[i + 1] == '-') break;

        if (c == '\'' || c == '"') {
            char q = c;
            std::string x;
            i++;
            while (i < n && s[i] != q) {
                if (s[i] == '\\' && i + 1 < n) {
                    x += s[i + 1];
                    i += 2;
                } else {
                    x += s[i++];
                }
            }
            if (i < n) i++;
            Token tok;
            tok.kind = Token::String;
            tok.text = x;
            out.push_back(tok);
            continue;
        }

        if (std::isalpha((unsigned char)c) || c == '_') {
            size_t j = i + 1;
            while (j < n && (std::isalnum((unsigned char)s[j]) || s[j] == '_' || s[j] == '$')) j++;
            Token tok;
            tok.kind = Token::Word;
            tok.text = s.substr(i, j - i);
            out.push_back(tok);
            i = j;
            continue;
        }

        if (std::isdigit((unsigned char)c) || ((c == '-' || c == '+') && i + 1 < n && std::isdigit((unsigned char)s[i + 1]))) {
            size_t j = i + 1;
            bool dot = false;
            while (j < n && (std::isdigit((unsigned char)s[j]) || (!dot && s[j] == '.'))) {
                if (s[j] == '.') dot = true;
                j++;
            }
            Token tok;
            tok.kind = Token::Number;
            tok.text = s.substr(i, j - i);
            out.push_back(tok);
            i = j;
            continue;
        }

        std::string two;
        if (i + 1 < n) two = s.substr(i, 2);
        if (two == "<=" || two == ">=" || two == "!=" || two == "<>") {
            Token tok;
            tok.kind = Token::Symbol;
            tok.text = two;
            out.push_back(tok);
            i += 2;
            continue;
        }
        Token tok;
        tok.kind = Token::Symbol;
        tok.text = std::string(1, c);
        out.push_back(tok);
        i++;
    }

    Token end;
    end.kind = Token::End;
    out.push_back(end);
    return out;
}

bool Parser::kw(const std::string& s) const
{
    return cur().kind == Token::Word && upper(cur().text) == upper(s);
}

bool Parser::sym(const std::string& s) const
{
    return cur().kind == Token::Symbol && cur().text == s;
}

bool Parser::accept(const std::string& s)
{
    if (kw(s)) {
        p_++;
        return true;
    }
    return false;
}

bool Parser::acceptSym(const std::string& s)
{
    if (sym(s)) {
        p_++;
        return true;
    }
    return false;
}

void Parser::need(const std::string& s)
{
    if (!accept(s)) throw std::runtime_error("expected " + s);
}

void Parser::needSym(const std::string& s)
{
    if (!acceptSym(s)) throw std::runtime_error("expected " + s);
}

std::string Parser::ident()
{
    if (cur().kind != Token::Word) throw std::runtime_error("expected identifier");
    return t_[p_++].text;
}

Value Parser::literal(DataType hint, bool use_hint)
{
    if (accept("NULL")) {
        if (use_hint) return Value::null(hint);
        return Value::null(DataType::Varchar);
    }

    if (accept("DEFAULT")) {
        Value v;
        if (use_hint) v = Value::null(hint);
        else v = Value::null(DataType::Varchar);
        v.s = "__DEFAULT__";
        return v;
    }

    if (cur().kind == Token::String) {
        std::string s = t_[p_++].text;
        if (use_hint) return Value::text(s, hint);
        return Value::text(s, DataType::Varchar);
    }

    if (cur().kind == Token::Number) {
        std::string s = t_[p_++].text;
        if (s.find('.') != std::string::npos || hint == DataType::Float) {
            return Value::floating(std::stod(s));
        }
        return Value::integer(std::stoll(s));
    }
    throw std::runtime_error("expected value");
}

ColumnRef Parser::columnRef()
{
    ColumnRef c;
    c.name = ident();
    if (acceptSym(".")) {
        c.table = c.name;
        c.name = ident();
    }
    return c;
}

std::vector<std::string> Parser::identList()
{
    std::vector<std::string> a;
    needSym("(");
    do {
        a.push_back(ident());
    } while (acceptSym(","));
    needSym(")");
    return a;
}

Condition Parser::condition()
{
    Condition c;
    c.lhs = columnRef();

    if (accept("IS")) {
        if (accept("NOT")) {
            need("NULL");
            c.op = Condition::IS_NOT_NULL;
        } else {
            need("NULL");
            c.op = Condition::IS_NULL;
        }
        return c;
    }

    if (accept("LIKE")) {
        c.op = Condition::LIKE;
        c.rhs.kind = Expr::Literal;
        c.rhs.value = literal();
        return c;
    }

    if (accept("IN")) {
        needSym("(");
        if (kw("SELECT")) {
            c.op = Condition::IN_SELECT;
            c.subquery = parseSelect();
            needSym(")");
            return c;
        }
        c.op = Condition::IN_LIST;
        do {
            c.list.push_back(literal());
        } while (acceptSym(","));
        needSym(")");
        return c;
    }

    std::string op;
    if (cur().kind == Token::Symbol) {
        op = cur().text;
        p_++;
    } else {
        throw std::runtime_error("expected operator");
    }
    if (op == "=") c.op = Condition::EQ;
    else if (op == "!=" || op == "<>") c.op = Condition::NE;
    else if (op == "<") c.op = Condition::LT;
    else if (op == "<=") c.op = Condition::LE;
    else if (op == ">") c.op = Condition::GT;
    else if (op == ">=") c.op = Condition::GE;
    else throw std::runtime_error("bad operator");

    if (acceptSym("(")) {
        if (!kw("SELECT")) throw std::runtime_error("expected select");
        c.subquery = parseSelect();
        c.sub_op = c.op;
        c.op = Condition::CMP_SELECT;
        needSym(")");
        return c;
    }

    if (cur().kind == Token::Word && !kw("NULL")) {
        c.rhs.kind = Expr::Column;
        c.rhs.col = columnRef();
    } else {
        c.rhs.kind = Expr::Literal;
        c.rhs.value = literal();
    }
    return c;
}

std::vector<Condition> Parser::whereList()
{
    std::vector<Condition> a;
    do {
        a.push_back(condition());
    } while (accept("AND"));
    return a;
}

SelectStmt* Parser::parseSelect()
{
    need("SELECT");
    accept("SQL_NO_CACHE");
    SelectStmt* s = new SelectStmt();
    do {
        Selector q;
        if (acceptSym("*")) {
            q.kind = Selector::Star;
            q.header = "*";
        } else if (cur().kind == Token::Word &&
                   (upper(cur().text) == "COUNT" || upper(cur().text) == "SUM" ||
                    upper(cur().text) == "AVG" || upper(cur().text) == "MIN" ||
                    upper(cur().text) == "MAX")) {
            q.kind = Selector::Aggregate;
            q.func = upper(cur().text);
            p_++;
            needSym("(");
            if (acceptSym("*")) q.col.name = "*";
            else q.col = columnRef();
            needSym(")");
            if (q.col.table.empty()) q.header = q.func + "(" + q.col.name + ")";
            else q.header = q.func + "(" + q.col.table + "." + q.col.name + ")";
        } else {
            q.kind = Selector::Column;
            q.col = columnRef();
            if (q.col.table.empty()) q.header = q.col.name;
            else q.header = q.col.table + "." + q.col.name;
        }

        if (accept("AS")) {
            q.alias = ident();
        } else if (cur().kind == Token::Word && !kw("FROM") && !kw("WHERE") && !kw("GROUP") &&
                   !kw("ORDER") && !kw("LIMIT") && !kw("OFFSET")) {
            q.alias = ident();
        }
        if (!q.alias.empty()) q.header = q.alias;

        s->selectors.push_back(q);
    } while (acceptSym(","));

    need("FROM");
    do {
        s->tables.push_back(ident());
        if (cur().kind == Token::Word && !kw("WHERE") && !kw("GROUP") && !kw("ORDER") &&
            !kw("LIMIT") && !kw("OFFSET") && !kw("AND")) {
            p_++;
        }
    } while (acceptSym(","));

    if (accept("WHERE")) s->where = whereList();

    if (accept("GROUP")) {
        need("BY");
        do {
            s->group_by.push_back(columnRef());
        } while (acceptSym(","));
    }

    if (accept("ORDER")) {
        need("BY");
        do {
            ColumnRef c = columnRef();
            bool asc = true;
            if (accept("ASC")) asc = true;
            else if (accept("DESC")) asc = false;
            s->order_by.push_back({c, asc});
        } while (acceptSym(","));
    }

    if (accept("LIMIT")) {
        if (cur().kind != Token::Number) throw std::runtime_error("bad limit");
        s->has_limit = 1;
        s->limit_num = (size_t)std::stoull(t_[p_++].text);
        if (accept("OFFSET")) {
            s->has_offset = 1;
            s->offset_num = (size_t)std::stoull(t_[p_++].text);
        }
    } else if (accept("OFFSET")) {
        s->has_offset = 1;
        s->offset_num = (size_t)std::stoull(t_[p_++].text);
        if (accept("LIMIT")) {
            s->has_limit = 1;
            s->limit_num = (size_t)std::stoull(t_[p_++].text);
        }
    }

    return s;
}

ForeignKey Parser::parseForeignTail(std::string name)
{
    ForeignKey f;
    f.name = name;

    need("KEY");
    if (cur().kind == Token::Word && !sym("(")) f.name = ident();
    f.columns = identList();

    need("REFERENCES");
    f.ref_table = ident();
    f.ref_columns = identList();

    while (accept("ON")) {
        if (accept("DELETE")) {
            need("CASCADE");
            f.on_delete_cascade = true;
        } else if (accept("UPDATE")) {
            need("CASCADE");
            f.on_update_cascade = true;
        } else {
            throw std::runtime_error("bad cascade");
        }
    }

    return f;
}

CreateTableStmt Parser::parseCreateTable()
{
    CreateTableStmt x;
    x.table = ident();
    x.meta.name = x.table;
    needSym("(");

    while (true) {
        std::string cname;
        if (accept("CONSTRAINT")) {
            cname = ident();
            if (accept("PRIMARY")) {
                need("KEY");
                x.meta.primary_key = identList();
                x.meta.primary_name = cname;
            } else if (accept("FOREIGN")) {
                x.meta.foreign_keys.push_back(parseForeignTail(cname));
            } else if (accept("UNIQUE")) {
                x.uniques.push_back({cname, identList()});
            } else {
                throw std::runtime_error("bad constraint");
            }
        } else if (accept("PRIMARY")) {
            need("KEY");
            if (cur().kind == Token::Word) cname = ident();
            x.meta.primary_key = identList();
            x.meta.primary_name = cname;
        } else if (accept("FOREIGN")) {
            x.meta.foreign_keys.push_back(parseForeignTail());
        } else if (accept("UNIQUE")) {
            if (cur().kind == Token::Word) cname = ident();
            x.uniques.push_back({cname, identList()});
        } else {
            Column c;
            c.name = ident();
            if (accept("INT") || accept("INTEGER")) {
                c.type = DataType::Int;
                c.size = 8;
            } else if (accept("FLOAT") || accept("DOUBLE")) {
                c.type = DataType::Float;
                c.size = 8;
            } else if (accept("DATE")) {
                c.type = DataType::Date;
                c.size = 10;
            } else if (accept("VARCHAR") || accept("CHAR")) {
                c.type = DataType::Varchar;
                needSym("(");
                if (cur().kind != Token::Number) throw std::runtime_error("bad varchar");
                c.size = std::stoul(t_[p_++].text);
                needSym(")");
            } else {
                throw std::runtime_error("bad type");
            }

            bool inline_pk = false;
            bool inline_unique = false;
            std::string uqname;
            while (!sym(",") && !sym(")") && !end()) {
                if (accept("NOT")) {
                    need("NULL");
                    c.nullable = false;
                } else if (accept("NULL")) {
                    c.nullable = true;
                } else if (accept("DEFAULT")) {
                    c.has_default = true;
                    c.default_value = literal(c.type, true);
                    if (c.default_value.is_null) c.default_value.type = c.type;
                } else if (accept("PRIMARY")) {
                    need("KEY");
                    inline_pk = true;
                    c.nullable = false;
                } else if (accept("UNIQUE")) {
                    inline_unique = true;
                } else {
                    break;
                }
            }
            x.meta.columns.push_back(c);

            if (inline_pk) x.meta.primary_key.push_back(c.name);
            if (inline_unique) {
                std::vector<std::string> cols;
                cols.push_back(c.name);
                x.uniques.push_back({uqname, cols});
            }
        }

        if (acceptSym(",")) continue;
        needSym(")");
        break;
    }
    return x;
}

AlterStmt Parser::parseAlter()
{
    AlterStmt a;
    need("TABLE");
    a.table = ident();
    if (accept("ADD")) {
        if (accept("CONSTRAINT")) {
            a.name = ident();
            if (accept("PRIMARY")) {
                a.kind = AlterStmt::AddPK;
                need("KEY");
                a.columns = identList();
            } else if (accept("FOREIGN")) {
                a.kind = AlterStmt::AddFK;
                a.fk = parseForeignTail(a.name);
            } else if (accept("UNIQUE")) {
                a.kind = AlterStmt::AddUnique;
                a.columns = identList();
            } else {
                throw std::runtime_error("bad constraint");
            }
        } else if (accept("INDEX") || accept("KEY")) {
            a.kind = AlterStmt::AddIndex;
            if (cur().kind == Token::Word) a.name = ident();
            a.columns = identList();
        } else if (accept("PRIMARY")) {
            a.kind = AlterStmt::AddPK;
            need("KEY");
            if (cur().kind == Token::Word) a.name = ident();
            a.columns = identList();
        } else if (accept("FOREIGN")) {
            a.kind = AlterStmt::AddFK;
            a.fk = parseForeignTail();
        } else if (accept("UNIQUE")) {
            a.kind = AlterStmt::AddUnique;
            if (cur().kind == Token::Word) a.name = ident();
            a.columns = identList();
        } else {
            throw std::runtime_error("bad alter add");
        }

    } else if (accept("DROP")) {
        if (accept("PRIMARY")) {
            need("KEY");
            a.kind = AlterStmt::DropPK;
            if (cur().kind == Token::Word) a.name = ident();
        } else if (accept("FOREIGN")) {
            need("KEY");
            a.kind = AlterStmt::DropFK;
            a.name = ident();
        } else if (accept("INDEX") || accept("KEY")) {
            a.kind = AlterStmt::DropIndex;
            if (sym("(")) {
                a.columns = identList();
            } else {
                a.name = ident();
                if (sym("(")) a.columns = identList();
            }
        } else {
            throw std::runtime_error("bad alter drop");
        }
    } else {
        throw std::runtime_error("bad alter");
    }
    return a;
}

Statement Parser::parse()
{
    Statement s;

    if (accept("CREATE")) {
        if (accept("DATABASE")) {
            s.kind = Statement::CreateDB;
            s.name = ident();
        } else if (accept("TABLE")) {
            s.kind = Statement::CreateTable;
            s.create_table = parseCreateTable();
        } else if (accept("INDEX")) {
            s.kind = Statement::CreateIndex;
            s.alter.kind = AlterStmt::AddIndex;
            if (cur().kind == Token::Word) {
                std::string first = ident();
                if (accept("ON")) {
                    s.alter.name = first;
                    s.alter.table = ident();
                } else {
                    s.alter.table = first;
                }
            }
            s.alter.columns = identList();
        } else {
            throw std::runtime_error("bad create");
        }

    } else if (accept("DROP")) {
        if (accept("DATABASE")) {
            s.kind = Statement::DropDB;
            s.name = ident();
        } else if (accept("TABLE")) {
            s.kind = Statement::DropTable;
            s.name = ident();
        } else if (accept("INDEX")) {
            s.kind = Statement::DropIndex;
            s.alter.kind = AlterStmt::DropIndex;
            std::string first = ident();
            if (accept("ON")) {
                s.alter.name = first;
                s.alter.table = ident();
                if (sym("(")) s.alter.columns = identList();
            } else {
                s.alter.table = first;
                if (sym("(")) s.alter.columns = identList();
                else s.alter.name = first;
            }
        } else {
            throw std::runtime_error("bad drop");
        }

    } else if (accept("SHOW")) {
        if (accept("DATABASES")) {
            s.kind = Statement::ShowDBs;
        } else if (accept("TABLES")) {
            s.kind = Statement::ShowTables;
        } else {
            throw std::runtime_error("bad show");
        }

    } else if (accept("USE")) {
        s.kind = Statement::UseDB;
        s.name = ident();

    } else if (accept("DESC") || accept("DESCRIBE")) {
        s.kind = Statement::DescTable;
        s.name = ident();

    } else if (accept("LOAD")) {
        s.kind = Statement::Load;
        need("DATA");
        need("INFILE");
        if (cur().kind != Token::String) throw std::runtime_error("bad file");
        s.load.file = t_[p_++].text;
        need("INTO");
        need("TABLE");
        s.load.table = ident();
        while (!end()) p_++;

    } else if (kw("ALTER")) {
        p_++;
        s.kind = Statement::Alter;
        s.alter = parseAlter();

    } else if (accept("INSERT")) {
        s.kind = Statement::Insert;
        need("INTO");
        s.insert.table = ident();
        need("VALUES");
        do {
            needSym("(");
            std::vector<Value> r;
            do {
                r.push_back(literal());
            } while (acceptSym(","));
            needSym(")");
            s.insert.rows.push_back(r);
        } while (acceptSym(","));

    } else if (accept("DELETE")) {
        s.kind = Statement::Delete;
        need("FROM");
        s.del.table = ident();
        if (accept("WHERE")) s.del.where = whereList();

    } else if (accept("UPDATE")) {
        s.kind = Statement::Update;
        s.update.table = ident();
        need("SET");
        do {
            std::string c = ident();
            needSym("=");
            s.update.set.push_back({c, literal()});
        } while (acceptSym(","));
        if (accept("WHERE")) s.update.where = whereList();

    } else if (kw("SELECT")) {
        s.kind = Statement::Select;
        s.select = parseSelect();

    } else if (accept("EXPLAIN")) {
        s.kind = Statement::Explain;
        s.select = parseSelect();

    } else {
        throw std::runtime_error("unknown statement");
    }

    return s;
}

}
