#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN="$ROOT/mydb"
DATA="$ROOT/.test-data"
SQL="$ROOT/.index-stress.sql"
rm -rf "$DATA"
"$BIN" -b --data_dir "$DATA" --init
python3 - <<'PY' > "$SQL"
print('CREATE DATABASE d;')
print('USE d;')
print('CREATE TABLE t (id INT NOT NULL, v INT, PRIMARY KEY (id));')
print('ALTER TABLE t ADD INDEX (v);')
for i in range(5000):
    print(f'INSERT INTO t VALUES ({i},7);')
print('SELECT COUNT(*) FROM t WHERE v = 7;')
print('SELECT COUNT(*) FROM t WHERE id >= 1000 AND id < 4000;')
PY
OUT=$("$BIN" -b --data_dir "$DATA" < "$SQL")
grep -q '^5000$' <<<"$OUT"
grep -q '^3000$' <<<"$OUT"
rm -f "$SQL"
rm -rf "$DATA"
echo index-stress-ok
