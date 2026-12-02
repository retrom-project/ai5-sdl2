#!/usr/bin/env bash
set -euo pipefail
ai5_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
python3 "$ai5_root/tools/build_retrom_candidate.py" "${1:?absolute empty output directory required}"
