# PythonBridge

[English](README.md)

PythonBridgeはWindows x64向けのGDExtensionです。GDScriptからPythonを呼び出し、NumPy配列をコピーせずに共有できます。変数はインスタンスごとに独立しています。同じプロセス内では、CPythonインタープリターとインポート済みのモジュールを共有します。

## PythonBridgeを導入する

Windows x64版のGodot 4.3以降と、通常のGILありの64ビット版CPython 3.11以降（3.x）を使います。以下の例ではPython 3.12を使います。最初の例にNumPyは不要です。

1. `demo/addons/python_bridge/bin/python_bridge.dll`の有無を確認します。ソースから導入する場合は、先に[拡張機能をビルド](#拡張機能をビルドする)します。
2. `demo/addons/python_bridge`フォルダーを丸ごとGodotプロジェクトの`addons`フォルダーにコピーします。
3. Godotでプロジェクトを開きます。`res://addons/python_bridge/python_bridge.gdextension`と`res://addons/python_bridge/bin/python_bridge.dll`があることを確認します。

## Pythonの関数を呼び出す

PythonBridgeはGodotのプロセス内でPythonを実行します。標準ライブラリを含む信頼できるPython環境を使います。環境に不備があると、初期化中にGodotが終了することがあります。

PowerShellで次のコマンドを実行し、使用中のPythonのDLLを探します。

```powershell
python -I -c "import sys, pathlib; print(pathlib.Path(sys.base_prefix) / ('python%d%d.dll' % sys.version_info[:2]))"
```

シーンのNodeに次のスクリプトをアタッチします。`C:/Python312/python312.dll`をコマンドで確認したパスに置き換えます。GDScriptではパスの区切りに`/`を使います。

```gdscript
extends Node

func _ready() -> void:
    OS.set_environment("PYTHONNET_PYDLL", "C:/Python312/python312.dll")
    var py := PythonBridge.new()
    if not py.last_error().is_empty():
        push_error(py.last_error())
        return

    var math_module := py.import_module("math")
    if math_module == null:
        push_error(py.last_traceback())
        return
    var sqrt := math_module.get_attr("sqrt")
    if sqrt == null:
        push_error(py.last_traceback())
        return
    var result := sqrt.invoke([81])
    if result == null:
        push_error(py.last_traceback())
        return
    print(result.as_float())
```

シーンを実行します。［出力］にPythonの`math.sqrt(81)`の計算結果として`9`または`9.0`が表示されます。

## Python環境を選ぶ

最初の`PythonBridge.new()`を呼び出す前に環境変数を設定します。起動元のシェルまたはGDScriptの`OS.set_environment()`を使います。Pythonを切り替えるときはGodotのプロセスを再起動します。拡張機能のDLLはそのまま使えます。

| 環境変数 | 用途 |
|---|---|
| `PYTHONNET_PYDLL` | PythonのDLLの絶対パスです。`PYTHONHOME`より優先します。 |
| `PYTHONHOME` | Pythonのインストール先です。DLLのパスを省略すると、このフォルダーの`python3.dll`を探します。 |
| `PYTHONBRIDGE_PATH` | モジュールの検索先をセミコロンで区切って指定します。初期化後に未登録のパスを`sys.path`の先頭に追加します。 |
| `PYTHONPATH` | Python自身が使う検索パスです。Windowsの`._pth`ファイルによって無効になることがあります。 |

DLLのパスと`PYTHONHOME`を両方とも省略すると、`python_bridge.dll`と同じフォルダーで`python3.dll`を探します。

- **仮想環境**ではベースのPythonのDLLを使います。`PYTHONBRIDGE_PATH`に仮想環境の`Lib/site-packages`を追加します。
- **Windows埋め込み版**では、パッケージ全体を任意のフォルダーに展開します。`PYTHONNET_PYDLL`にバージョン番号付きのDLLを指定します。標準ライブラリのZIPと`._pth`はDLLと同じ場所に残します。`PYTHONBRIDGE_PATH`を使えば`._pth`の編集は不要です。配布時はPython環境と外部モジュールをGodotのPCKの外に置きます。

## 自作のPythonモジュールを読み込む

次の関数を`res://python/numbers_demo.py`に保存します。

```python
def scale(options):
    return [x * options.factor for x in options.values]
```

最初の例の`_ready()`で、DLLの設定行を残します。その後の処理を次のコードに置き換え、1段インデントします。以降の例も、関数定義を除いてGDScriptの関数内に記述します。

```gdscript
OS.set_environment("PYTHONBRIDGE_PATH", ProjectSettings.globalize_path("res://python"))
var py := PythonBridge.new()
var tools := py.import_module("numbers_demo")
if tools == null:
    push_error(py.last_traceback())
    return
var options := py.create_scope({"values": [2, 4, 6], "factor": 3})
var result := tools.get_attr("scale").invoke([options])
if result == null:
    push_error(py.last_traceback())
    return
print(result.as_array()) # [6, 12, 18]
print(result.get_item(1).as_int()) # 12
```

## Pythonの値を扱う

| 目的 | メソッド |
|---|---|
| ブリッジの名前空間で文を実行する | `execute(code)`は成否を真偽値で返します。 |
| 式の結果を文字列で取得する | `evaluate(expression)`を使います。 |
| Pythonの値を保持する | `evaluate_object(expression)`は`PythonObject`を返します。 |
| ブリッジの名前空間にある関数を呼ぶ | `call_object("len", [[1, 2]])`を使います。 |
| 読み込んだモジュールの関数を呼ぶ | `module.get_attr("function_name").invoke([arg])`を使います。 |

信頼できるコードだけを実行します。`call_object()`、`call_array()`、`call_buffer()`は関数名もPython式として評価します。ユーザーの入力値は引数として渡します。

オブジェクトの取得や呼び出しに失敗すると、Godotの`null`が返ります。Pythonの戻り値が`None`の場合は、`is_none()`が`true`になる`PythonObject`が返ります。

- `create_scope(dict)`は`types.SimpleNamespace`を生成します。`args.value`形式の属性を読むPython関数には`fn.invoke([args])`で渡します。属性は`get_attr()`と`set_attr()`で操作できます。直接渡した`Dictionary`はPythonの辞書になります。
- `get_item(key)`で添字や辞書キーを指定できます。`type_name()`で型名を取得し、`as_int()`、`as_float()`、`as_bool()`、`as_string()`で値を変換できます。`as_array()`は数値、真偽値、文字列、Noneを含むリストとタプルを再帰的に変換します。変換エラー時は型の既定値が返るため、直後に`py.last_error()`を確認してください。
- `as_buffer()`はC順序の連続した多次元数値配列もコピーせずに保持します。`ndim()`と`shape()`で形状を確認できます。`read_number()`の添字は一次元として数えます。`copy_bytes()`は独立した`PackedByteArray`を作ります。
- `invoke_captured(args)`は`result`、`stdout`、`stderr`を含む辞書を返します。準備に失敗した場合は空の辞書、呼び出し中の例外では`result`が`null`になります。`last_traceback()`は次の操作の前に読み取ってください。Pythonの標準ストリームは全スレッドで共有されるため、ログ取得中は他のPython処理の出力も混ざることがあります。
- `PythonObject`は元のブリッジを保持し、そのロックを使います。`Thread.start()`にメソッドを渡す場合は、完了まで呼び出し対象の参照を保持してください。[テスト例](demo/objects.gd)も参照してください。

## GDScriptとPythonから互いの関数を呼び出す

最後の引数に辞書を渡すと、Pythonのキーワード引数を指定できます。Pythonの反復可能なオブジェクトを `for` で走査すると、各要素を `PythonObject` として受け取れます。

```gdscript
var py := PythonBridge.new()
var values := py.call_object("sorted", [[1, 3, 2]], {"reverse": true})
for item in values:
    print(item.as_int())

py.set_var("double_it", func(x): return x * 2)
print(py.evaluate("double_it(21)"))
var triple := py.evaluate_object("lambda x: x * 3").as_callable()
print(triple.call(7))
```

Godotのオブジェクトやシグナルはメインスレッドで渡し、呼び出してください。`py.set_var("node", node)` で渡したオブジェクトは、Pythonから `node.get("name")`、`node.set("name", "NewName")`、`node.call("get_child_count")` で操作できます。Python側の参照はオブジェクトの寿命を延ばしません。

シグナルには `event.connect(fn)`、`event.emit(value)`、`event.disconnect(fn)` が使えます。接続中は関数とブリッジが保持されるため、使い終わったら同じ関数で解除してください。[双方向の呼び出し例](demo/interop.gd)も参照してください。

`to_variant()` はPythonのリストや辞書を再帰的に変換します。失敗したときは次の操作の前に `py.last_exception()` を保存すると、後から例外の型、メッセージ、トレースバックを確認できます。

`PackedByteArray`、`PackedFloat32Array`、`PackedFloat64Array`、`PackedVector3Array` は読み取り専用の `memoryview` としてコピーせずに渡せます。ベクトルは成分順に並びます。Godot側で配列を変更しても、既存のビューには変更が反映されません。

## Pythonのバイト配列を共有する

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

使用するPython環境にNumPyをインストールします。仮想環境を使う場合は、最初のブリッジを作る前に`PYTHONBRIDGE_PATH`を設定します。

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

`call_array()`は結果をブリッジに保持し、成功したかどうかを真偽値で返します。`call_buffer()`も結果を保持し、成功時は`PythonBuffer`、失敗時は`null`を返します。どちらも位置引数に`bool`、`int`、`float`、`String`、`Array`、`Dictionary`、`PythonObject`、`PythonBuffer`、`null`を指定できます。`Array`はPythonのリストに変換します。`PythonBuffer`は元のPythonオブジェクトを渡します。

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

## エラーの原因を調べる

| 症状 | 確認すること |
|---|---|
| Godotが`PythonBridge`を認識しない | アドオンとDLLの配置を確認します。ビルド後にプロジェクトを開き直します。 |
| `Cannot load`が表示される | DLLの絶対パスを確認します。GodotとPythonはどちらもWindows x64版を使います。 |
| `ModuleNotFoundError`が発生する | `py.evaluate("__import__('sys').path")`で検索先を確認します。初期化前にモジュールの親フォルダーを`PYTHONBRIDGE_PATH`に追加します。 |
| 呼び出しが`null`を返す | 直後に`py.last_traceback()`を確認します。次の呼び出しでエラー情報が消えることがあります。 |

## 拡張機能をビルドする

Git、C++コンパイラーのMinGW-w64、ビルドツールのSCons、開発用ヘッダーを含むCPythonを用意します。リポジトリのルートでPowerShellを開き、次のコマンドを実行します。

```powershell
git submodule update --init --recursive
scons
```

SConsはgodot-cpp 10.0.0-stableと拡張機能をビルドします。既定値は`api_version=4.3`と`target=template_release`です。`demo/addons/python_bridge/bin`に`python_bridge.dll`を配置します。ビルドにはCPython 3.11のLimited APIを使います。`scons python=C:/Python312/python.exe`でヘッダーの取得元を指定できます。この設定はビルド時だけ有効です。

## テストを実行する

テスト用のNumPy環境を`uv`で作成します。Godotのコンソール版のパスはインストール先に合わせます。リポジトリのルートで新しいPowerShellを開き、次のコマンドを実行します。

```powershell
$godot = "C:/Godot/Godot_v4.3-stable_win64_console.exe"
uv venv --python 3.12 .venv
uv pip install --python .venv/Scripts/python.exe numpy==2.3.5
$env:PYTHONPATH = (Resolve-Path .venv/Lib/site-packages).Path
$env:PYTHONHOME = & .venv/Scripts/python.exe -I -c "import sys; print(sys.base_prefix)"
& $godot --headless --path demo --import
& $godot --headless --path demo --script test.gd
& $godot --headless --path demo --script objects.gd
& $godot --headless --path demo --script interop.gd
& $godot --headless --path demo --script threads.gd
& $godot --headless --path demo --script bench.gd
```

テスト結果に`PASS`が表示されることを確認します。ベンチマークは実行時間の中央値をマイクロ秒単位で表示します。

### GodotHubで複数のPythonバージョンを検証する

Scoop版GodotHubのCLIでGodot 4.3と4.8の標準版を用意します。導入済みのバージョンはインストールを省略します。スクリプトは各テスト前にDLLのSHA-256を比較し、CPython 3.11、3.12、3.13でNumPy 2.3.5を使います。埋め込み版の例では展開済みのパスを指定します。

```powershell
godothub install 4.3-stable
godothub install 4.8-stable
./test_abi.ps1
./test_abi.ps1 -Embedded @{'3.11'='bin/embedded-3.11.9'; '3.12'='bin/embedded-3.12.10'; '3.13'='bin/embedded-3.13.9'}
```
