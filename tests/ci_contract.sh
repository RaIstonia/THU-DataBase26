#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN="$ROOT/mydb"
DATA="$ROOT/.test-data"
CSV="$ROOT/.bulk.csv"
rm -rf "$DATA"
"$BIN" -b --data_dir "$DATA" --init
OUT=$(printf '%s\n' 'CREATE DATABASE d;' 'USE d;' 'CREATE TABLE t (id INT NOT NULL, x FLOAT, PRIMARY KEY (id));' 'INSERT INTO t VALUES (1,1.2);' 'SELECT * FROM t;' | "$BIN" -b --data_dir "$DATA")
grep -q '^rows$' <<<"$OUT"
grep -q '^1,1.20$' <<<"$OUT"
[[ $(grep -c '^@$' <<<"$OUT") -eq 5 ]]
printf '2,2.50\n3,3.75\n' > "$CSV"
OUT2=$("$BIN" -b --data_dir "$DATA" -f "$CSV" -t t -d d)
grep -q '^rows$' <<<"$OUT2"
grep -q '^2$' <<<"$OUT2"
OUT3=$(printf '%s\n' 'SELECT COUNT(*) FROM t;' | "$BIN" -b --data_dir "$DATA" -d d)
grep -q '^3$' <<<"$OUT3"
"$BIN" -b --data_dir "$DATA" --init
[[ ! -d "$DATA/d" ]]
rm -f "$CSV"
rm -rf "$DATA"
echo ci-contract-ok
