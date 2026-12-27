#include "common/value.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <unistd.h>
#include <sys/wait.h>

using namespace std;

// 每段文本先写字节数，正文可以包含引号和换行。
static void writeText(FILE* file, const string& text)
{
    if (fprintf(file, "%zu\n", text.size()) < 0 ||
        fwrite(text.data(), 1, text.size(), file) != text.size()) {
        throw runtime_error("Cannot write semantic input");
    }
}

void semanticScores(vector<Row>& keys, int column, const string& question)
{
    if (keys.empty()) {
        return;
    }
    unique_ptr<FILE, decltype(&fclose)> input(tmpfile(), fclose);
    unique_ptr<FILE, decltype(&fclose)> output(tmpfile(), fclose);
    if (!input || !output) {
        throw runtime_error("Cannot open temporary files");
    }

    writeText(input.get(), question);
    int count = 0;
    for (const Row& row : keys) {
        if (!row[column].isNull) {
            writeText(input.get(), row[column].s);
            count++;
        }
    }
    if (count == 0) {
        return;
    }
    if (fflush(input.get()) != 0) {
        throw runtime_error("Cannot flush semantic input");
    }
    rewind(input.get());

    // 子进程只读候选文本，返回顺序与输入一一对应。
    pid_t pid = fork();
    if (pid == 0) {
        if (dup2(fileno(input.get()), STDIN_FILENO) < 0 ||
            dup2(fileno(output.get()), STDOUT_FILENO) < 0) {
            _exit(1);
        }
        execl(".semantic-local/venv/bin/python", "python", "tools/semantic/score.py", (char*)nullptr);
        _exit(1);
    }
    int status;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        throw runtime_error("Semantic scoring failed. Check tools/semantic/setup.sh and text length");
    }

    rewind(output.get());
    for (Row& row : keys) {
        if (!row[column].isNull) {
            double score;
            if (fscanf(output.get(), "%lf", &score) != 1 || !isfinite(score)) {
                throw runtime_error("Invalid similarity score");
            }
            row[column] = makeFloat(score);
        }
    }
}
