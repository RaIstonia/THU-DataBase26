#include "engine.hpp"
#include <iostream>

using namespace tinydb;

static void printResult(const QueryResult& r, bool batch)
{
    if (!r.header.empty()) {
        for (size_t i = 0; i < r.header.size(); i++) {
            if (i) std::cout << ',';
            std::cout << r.header[i];
        }
        std::cout << '\n';
        for (size_t rno = 0; rno < r.rows.size(); rno++) {
            const std::vector<Value>& row = r.rows[rno];
            for (size_t i = 0; i < row.size(); i++) {
                if (i) std::cout << ',';
                std::cout << valueText(row[i]);
            }
            std::cout << '\n';
        }
    }

    if (!r.extra_lines.empty()) {
        std::cout << '\n';
        for (size_t i = 0; i < r.extra_lines.size(); i++) {
            std::cout << r.extra_lines[i] << '\n';
        }
    }

    if (batch) std::cout << "@\n";
    std::cout.flush();
}

int main(int argc, char** argv)
{
    bool batch = false;
    bool init = false;
    std::string file, table, db;
    std::string data = "./data";

    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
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
            data = argv[++i];
        }
    }

    try {
        Engine eng(data, batch);
        if (init) {
            eng.init();
            return 0;
        }

        if (!db.empty() && !eng.setDatabase(db)) {
            if (batch) {
                QueryResult r;
                r.error = true;
                r.error_message = "database not found";
                r.header.push_back("!ERROR");
                r.rows.push_back({Value::text("database not found")});
                printResult(r, true);
            }
            return 1;
        }

        if (!file.empty() || !table.empty()) {
            if (file.empty() || table.empty() || db.empty()) {
                std::cerr << "-f, -t and -d are required together\n";
                return 2;
            }
            QueryResult r = eng.bulkLoad(file, table, db);
            printResult(r, batch);
            if (r.error) return 1;
            return 0;
        }

        if (batch) {
            std::string line;
            while (std::getline(std::cin, line)) {
                line = trim(line);
                if (line.empty() || line.rfind("--", 0) == 0) continue;
                if (lower(line) == "exit") break;

                try {
                    Parser p(line);
                    Statement s = p.parse();
                    printResult(eng.execute(s), true);
                } catch (const std::exception& e) {
                    QueryResult r;
                    r.error = true;
                    r.header.push_back("!ERROR");
                    r.rows.push_back({Value::text(e.what())});
                    printResult(r, true);
                }
            }
        } else {
            std::string all, line;
            while (true) {
                if (eng.currentDatabase().empty()) std::cout << "tinydb> ";
                else std::cout << eng.currentDatabase() << "> ";
                if (!std::getline(std::cin, line)) break;
                if (lower(trim(line)) == "exit") break;

                all += line;
                all += ' ';
                if (trim(line).empty() || trim(line).back() != ';') continue;

                try {
                    Parser p(all);
                    Statement s = p.parse();
                    printResult(eng.execute(s), false);
                } catch (const std::exception& e) {
                    std::cout << "ERROR: " << e.what() << '\n';
                }
                all.clear();
            }
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
