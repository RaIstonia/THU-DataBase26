#include "parser/parser.h"
#include "query/executor.h"
#include "system/catalog.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std;

// 批处理模式（-b）：评测用的格式，逗号分隔，每条语句的输出最后跟一行 @
static void printBatch(const QueryResult& r)
{
    if (!r.header.empty()) {
        for (int i = 0; i < (int)r.header.size(); i++) {
            if (i > 0) cout << ",";
            cout << r.header[i];
        }
        cout << "\n";
        for (const Row& row : r.rows) {
            for (int i = 0; i < (int)row.size(); i++) {
                if (i > 0) cout << ",";
                cout << valueToString(row[i]);
            }
            cout << "\n";
        }
    }
    if (!r.tail.empty()) {
        cout << "\n";
        for (const string& line : r.tail) {
            cout << line << "\n";
        }
    }
    cout << "@" << endl;
}

// 交互模式：画成一个带边框的表格
static void printTable(const QueryResult& r)
{
    if (r.header.empty()) {
        cout << "OK" << endl;
        return;
    }

    int n = r.header.size();
    vector<int> width(n);
    for (int i = 0; i < n; i++) {
        width[i] = r.header[i].size();
    }
    for (const Row& row : r.rows) {
        for (int i = 0; i < n && i < (int)row.size(); i++) {
            width[i] = max(width[i], (int)valueToString(row[i]).size());
        }
    }

    string line = "+";
    for (int i = 0; i < n; i++) {
        line += string(width[i] + 2, '-') + "+";
    }

    cout << line << "\n|";
    for (int i = 0; i < n; i++) {
        cout << " " << r.header[i] << string(width[i] - r.header[i].size(), ' ') << " |";
    }
    cout << "\n" << line << "\n";
    for (const Row& row : r.rows) {
        cout << "|";
        for (int i = 0; i < n; i++) {
            string s = valueToString(row[i]);
            cout << " " << s << string(width[i] - s.size(), ' ') << " |";
        }
        cout << "\n";
    }
    cout << line << "\n";
    cout << r.rows.size() << " row(s)\n";

    for (const string& t : r.tail) {
        cout << t << "\n";
    }
    cout << endl;
}

int main(int argc, char** argv)
{
    bool batch = false;
    bool init = false;
    string dataDir = "./data";
    string file, table, db;

    for (int i = 1; i < argc; i++) {
        string a = argv[i];
        if (a == "-b" || a == "--batch") {
            batch = true;
        } else if (a == "--init") {
            init = true;
        } else if ((a == "-f" || a == "--file") && i + 1 < argc) {
            file = argv[++i];
        } else if ((a == "-t" || a == "--table") && i + 1 < argc) {
            table = argv[++i];
        } else if ((a == "-d" || a == "--database") && i + 1 < argc) {
            db = argv[++i];
        } else if (a == "--data_dir" && i + 1 < argc) {
            dataDir = argv[++i];
        }
    }

    Catalog catalog(dataDir);
    Executor executor(catalog);

    if (init) {
        catalog.initAll();
        return 0;
    }

    try {
        if (db != "") {
            catalog.useDatabase(db);
        }
        // 直接从命令行导入：./mydb -d DB -t TABLE -f data.csv
        if (file != "" || table != "") {
            if (file == "" || table == "" || db == "") {
                cerr << "-f, -t and -d must be given together" << endl;
                return 1;
            }
            QueryResult r = executor.loadFile(file, table);
            printBatch(r);
            return 0;
        }
    } catch (const exception& e) {
        if (batch) {
            cout << "!ERROR\n" << e.what() << "\n@" << endl;
        } else {
            cerr << "ERROR: " << e.what() << endl;
        }
        return 1;
    }

    if (batch) {
        // 一行一条语句
        string line;
        while (getline(cin, line)) {
            line = trim(line);
            if (line == "" || line.substr(0, 2) == "--") {
                continue;
            }
            if (toLower(line) == "exit" || toLower(line) == "exit;") {
                break;
            }
            try {
                Parser parser(line);
                Statement s = parser.parse();
                printBatch(executor.execute(s));
            } catch (const exception& e) {
                cout << "!ERROR\n" << e.what() << "\n@" << endl;
            }
        }
        return 0;
    }

    // 交互模式：一条语句可以分好几行输入，读到分号才执行
    cout << "Welcome to mydb. Type exit to quit." << endl;
    string sql, line;
    while (true) {
        if (sql == "") {
            string cur = catalog.currentDatabase();
            cout << (cur == "" ? "mydb" : cur) << "> ";
        } else {
            cout << "    -> ";
        }
        cout.flush();
        if (!getline(cin, line)) {
            break;
        }

        string t = toLower(trim(line));
        if (sql == "" && (t == "exit" || t == "exit;" || t == "quit")) {
            break;
        }
        sql += line + " ";
        if (trim(sql) == "") {
            sql = "";
            continue;
        }
        if (trim(line) == "" || trim(line).back() != ';') {
            continue;
        }

        try {
            Parser parser(sql);
            Statement s = parser.parse();
            printTable(executor.execute(s));
        } catch (const exception& e) {
            cout << "ERROR: " << e.what() << endl;
        }
        sql = "";
    }
    return 0;
}
