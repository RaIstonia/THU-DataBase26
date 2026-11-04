#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")" && pwd)
bash "$ROOT/smoke.sh"
bash "$ROOT/constraints.sh"
bash "$ROOT/optional.sh"
bash "$ROOT/ci_contract.sh"
bash "$ROOT/index_stress.sh"
