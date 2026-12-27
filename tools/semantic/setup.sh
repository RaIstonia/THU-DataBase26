#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
dir=.semantic-local
mkdir -p "$dir/model"
python3 -m venv "$dir/venv"
"$dir/venv/bin/python" -m pip install numpy==1.26.4 onnxruntime==1.19.2 tokenizers==0.15.2
cd "$dir/model"
base=https://www.modelscope.cn/models/Xenova/bge-small-zh-v1.5/resolve/master
for f in tokenizer.json onnx/model_quantized.onnx; do
    name=${f##*/}
    if [ ! -f "$name" ]; then
        curl -fL --retry 2 "$base/$f" -o "$name.part"
        mv "$name.part" "$name"
    fi
done
shasum -a 256 -c <<'SUM'
15b717c382bcb518ba457b93ea6850ede7f4f1cd8937454aa06972366cd19bcc  model_quantized.onnx
48cea5d44424912a6fd1ea647bf4fe50b55ab8b1e5879c3275f80e339e8fae26  tokenizer.json
SUM
