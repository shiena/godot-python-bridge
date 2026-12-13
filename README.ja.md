# PythonBridge

[English](README.md)

PythonBridgeはWindows x64向けのGDExtensionです。GDScriptからPythonを呼び出し、NumPy配列をコピーせずに共有できます。変数はインスタンスごとに独立しています。同じプロセス内では、CPythonインタープリターとインポート済みのモジュールを共有します。

## ビルドとテスト

Windows x64版のCPython（開発用ヘッダーとライブラリを含む）、`uv`、MinGW-w64、SConsを用意します。PowerShellでリポジトリのルートに移動してください。

Scoop版GodotHub（GOLEM）のCLIを使います。標準版を導入済みの場合は`godothub install`を省略できます。`godothub versions`の出力からコンソール版のパスを取得します。

`scons`はサブモジュールのgodot-cpp 10.0.0-stableとアドオンをまとめてビルドします。既定値は`api_version=4.3`、`target=template_release`です。`bin/windows`に生成したDLLとCPythonのDLLを`demo/addons/python_bridge/bin`に配置します。

対象のCPythonは`python=`で指定します。省略時はPATH上の`python`を使います。仮想環境を指定すると、そのベース環境のヘッダー、ライブラリ、DLLを使います。例えば3.12では`python312.lib`にリンクし、実行時に`python312.dll`を読み込みます。3.13に切り替えるには再ビルドし、`PYTHONHOME`とNumPyの環境も合わせてください。CPython 3.12と3.13でGodot 4.3 stableと4.8 stableのテストを実施しました。

```powershell
git submodule update --init --recursive
godothub install 4.3-stable
$editor = godothub --no-color versions | ForEach-Object {
    if ($_ -match '^\s*4\.3-stable\s+(.+\.exe)$') { $Matches[1] }
}
if (!$editor) { throw "Godot 4.3 stable not found" }
$godot = $editor -replace '\.exe$', '_console.exe'
uv venv --python 3.12 .venv
uv pip install --python .venv/Scripts/python.exe numpy==2.5.5
$env:PYTHONPATH = (Resolve-Path .venv/Lib/site-packages).Path
scons python=.venv/Scripts/python.exe
$env:PYTHONHOME = & .venv/Scripts/python.exe -I -c "import sys; print(sys.base_prefix)"
& $godot --headless --path demo --import
& $godot --headless --path demo --script test.gd
& $godot --headless --path demo --script threads.gd
& $godot --headless --path demo --script bench.gd
```

テスト結果に`PASS`と表示されることを確認します。ベンチマークは実行時間の中央値をマイクロ秒単位で表示します。

**Godotを起動する前に**、起動に使うシェルで`PYTHONHOME`と`PYTHONPATH`を設定します。アドオンにはPython標準ライブラリが含まれていません。Python環境に不備があると、初期化中にGodotが終了することがあります。

既存のプロジェクトでは、`demo/addons/python_bridge`を`bin`ごとプロジェクトの`addons`ディレクトリにコピーします。配布用パッケージの作成には未対応です。

## Pythonのバイト配列を共有する

信頼できるPythonコードだけを実行してください。ブリッジは関数名もPython式として評価します。次の例はGDScriptの関数内に記述します。

```gdscript
var py := PythonBridge.new()
if not py.execute("buf = bytearray(1024)") or not py.share("buf"):
    push_error(py.last_error())
    return
py.write_byte(0, 42)
print(py.evaluate("buf[0]"))
print(py.address(), " / ", py.size())
```

`evaluate()`は文字列を返します。空文字列が返った場合は`last_error()`を確認します。`share()`で`bytearray`を共有している間はサイズを変更できません。`read_byte()`は範囲外で`-1`を返します。`write_byte()`は引数が無効な場合や読み取り専用の場合に`false`を返します。

## NumPy配列を受け取る

```gdscript
var py := PythonBridge.new()
if not py.execute("""
import numpy as np
def generate(n, scale):
    return np.arange(n, dtype=np.float32) * scale
"""):
    push_error(py.last_error())
    return
if not py.call_array("generate", [8, 0.5]):
    push_error(py.last_error())
    return
print(py.address(), " / ", py.count(), " / ", py.size())
print(py.read_number(3))
```

`call_array()`は結果をブリッジに保持し、成功したかどうかを真偽値で返します。`call_buffer()`も結果を保持し、成功時は`PythonBuffer`、失敗時は`null`を返します。どちらも位置引数に`bool`、`int`、`float`、`String`、`Array`、`PythonBuffer`、`null`を指定できます。`Array`はPythonのリストに変換します。`PythonBuffer`は元のPythonオブジェクトを渡します。

戻り値には、C順序で連続した1次元配列を使います。対応する型はネイティブバイト順の整数、`float32`、`float64`です。Python側の`ravel()`で1次元に変換するときにコピーが発生する場合があります。ブリッジは戻り値をコピーせずに保持します。

この例では8要素（32バイト）の配列を受け取ります。`read_number(3)`は`1.5`を返します。

- `count()`は要素数、`size()`はバイト数を返します。`buffer_format()`はPythonのバッファ形式を返します。`float32`の場合は`f`です。
- `read_number()`は倍精度浮動小数点数を返します。範囲外では`NaN`を返します。大きな整数は丸められる場合があります。
- `buffer.copy_float32()`は独立した`PackedFloat32Array`を作成します。入力が`float32`以外の場合は空配列を返します。

**ポインタの有効期間**　`share()`、`call_array()`、`call_buffer()`は成功時に現在のバッファを置き換えます。ネイティブコードで`address()`と`size()`を使う間は、戻り値の`PythonBuffer`か`py.current_buffer()`の参照を保持してください。参照があれば、ブリッジを解放した後もデータを使えます。元の配列への変更も反映されます。共有中は配列のサイズを強制的に変更しないでください。

## ワーカースレッドでPythonを実行する

NumPyの例で`generate()`を定義したブリッジを使います。

```gdscript
func compute(py: PythonBridge) -> PythonBuffer:
    return py.call_buffer("generate", [100000, 0.5])
```

`Thread`では`thread.start(compute.bind(py))`で実行し、`thread.wait_to_finish()`で結果を受け取ります。`WorkerThreadPool`では事前に配列を確保し、タスクごとに別の要素に結果を保存します。`wait_for_task_completion()`の後で結果を読み取ります。[スレッドテスト](demo/threads.gd)に両方の実行例があります。

同じブリッジへのPython呼び出しは順番に実行します。Pythonがグローバルインタープリターロック（GIL）を解放すると、別のブリッジで並行して処理できます。`last_error()`と`current_buffer()`は全ジョブで共有するブリッジの最新状態を返します。

`read_number()`、`read_byte()`、`write_byte()`、`copy_float32()`はGILとバッファごとのロックを使います。別のビュー、生ポインタ、GILを解放するNumPy演算からのアクセスは別途同期してください。ワーカーごとに専用の配列を用意し、受け渡し後は変更しない運用を推奨します。

## GILの取得をまとめる

`with_gil()`は引数のない`Callable`を呼び出し元のスレッドで同期実行し、結果を返します。同じスレッドで入れ子にすると、最も外側のスコープだけがGILを取得・解放します。単発の呼び出しでは自動で取得します。

**デッドロックの防止**　コールバック中はブリッジのロックを保持します。`await`、ジョブの完了待ち、ブロッキングI/Oはコールバックの外で実行してください。別のスレッドが使用中のブリッジを入れ子で呼び出すと、待機せずに失敗します。

```gdscript
var result: PythonBuffer = py.with_gil(func():
    var a := py.call_buffer("generate", [100000, 0.5])
    if a == null:
        return null
    return py.call_buffer("np.sin", [a])
)
```

`np.sin()`は出力用の配列を新たに作成します。NumPyはコールバック内でもGILを解放する場合があります。スコープだけでは共有データの排他制御を保証できません。`Callable`が無効な場合は`null`を返します。Pythonの例外は各メソッドの戻り値と`last_error()`で確認します。
