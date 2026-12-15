# PythonBridge

[English](README.md)

PythonBridgeはGDExtensionです。GDScriptからPythonを呼び出し、NumPy配列をコピーせずに共有できます。変数はインスタンスごとに独立しています。同じプロセス内では、CPythonインタープリターとインポート済みのモジュールを共有します。

## PythonBridgeを導入する

Godot 4.3以降と、通常のGILありの64ビット版CPython 3.11以降（3.x）を使います。以下の例ではPython 3.12を使います。最初の例にNumPyは不要です。

PythonとGodotのCPUアーキテクチャをそろえてください。配布用ZIPには次の3種類のライブラリが含まれます。Godotが実行環境に合わせてライブラリを選択します。

| 実行環境 | アドオンの `bin/` にあるファイル |
|---|---|
| Windows x86_64 | `python_bridge.dll` |
| Linux x86_64 (glibc) | `libpython_bridge.x86_64.so` |
| Linux ARM64 (glibc) | `libpython_bridge.arm64.so` |

### GitHub Releasesからインストールする

1. [GitHub Releases](https://github.com/shiena/godot-python-bridge/releases)で使いたいバージョンを開きます。
2. ［Assets］から`godot-python-bridge-vX.Y.Z.zip`をダウンロードします。`X.Y.Z`はバージョン番号です。［Source code (zip)］にはビルド済みのライブラリが含まれません。
3. ZIP内の`addons/python_bridge/`だけを、フォルダー構成を保ったままプロジェクトのルート（`project.godot`があるフォルダー）に展開します。
4. プロジェクトのルートから見て、`addons/python_bridge/python_bridge.gdextension`があることを確認します。
5. Godotでプロジェクトを開きます。すでに開いている場合は開き直します。GodotがGDExtensionを自動的に読み込みます。

ソースから使う場合は、[拡張機能をビルド](#拡張機能をビルドする)してから、`demo/addons/python_bridge/`をプロジェクトの`addons/`にコピーします。

## Pythonの関数を呼び出す

PythonBridgeはGodotのプロセス内でPythonを実行します。標準ライブラリを含む信頼できるPython環境を使います。環境に不備があると、初期化中にGodotが終了することがあります。

### Windows

PowerShellで次のコマンドを実行し、使用中のPythonのDLLを探します。

```powershell
python -I -c "import sys, pathlib; print(pathlib.Path(sys.base_prefix) / ('python%d%d.dll' % sys.version_info[:2]))"
```

### Linux

共有ライブラリを含むCPythonを用意します。次のコマンドでライブラリと標準ライブラリの場所を指定します。同じシェルからGodotを起動してください。

```bash
export PYTHONNET_PYDLL="$(python3 -I -c 'import os, sysconfig as s; print(os.path.join(s.get_config_var("LIBDIR"), s.get_config_var("INSTSONAME")))')"
export PYTHONHOME="$(python3 -I -c 'import sys; print(sys.base_prefix)')"
test -f "$PYTHONNET_PYDLL" && echo "$PYTHONNET_PYDLL"
```

パスが表示されない場合は、`PYTHONNET_PYDLL`に実在する共有ライブラリの絶対パスを指定します。Ubuntu 24.04のx86_64版では、例として`/usr/lib/x86_64-linux-gnu/libpython3.12.so.1.0`を使えます。

### GDScript

シーンのNodeに次のスクリプトをアタッチします。Windowsでは`C:/Python312/python312.dll`をコマンドで確認したパスに置き換えます。GDScriptではパスの区切りに`/`を使います。

```gdscript
extends Node

func _ready() -> void:
    if OS.get_name() == "Windows":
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

最初の`PythonBridge.new()`を呼び出す前に環境変数を設定します。起動元のシェルまたはGDScriptの`OS.set_environment()`を使います。Pythonを切り替えるときはGodotのプロセスを再起動します。同じOSとCPU向けの拡張ライブラリはそのまま使えます。

| 環境変数 | 用途 |
|---|---|
| `PYTHONNET_PYDLL` | DLLまたはLinuxのlibpython共有ライブラリの絶対パスです。Linuxでは必須です。 |
| `PYTHONHOME` | Pythonのインストール先です。Linuxでは直下に`lib/python3.X/encodings`が必要です。WindowsではDLLのパスを省略すると、ここで`python3.dll`を探します。 |
| `PYTHONBRIDGE_PATH` | モジュールの検索先をWindowsでは`;`、Linuxでは`:`で区切って指定します。初期化後に未登録のパスを`sys.path`の先頭に追加します。 |
| `PYTHONPATH` | Python自身が使う検索パスです。Windowsの`._pth`ファイルによって無効になることがあります。 |

WindowsではDLLのパスと`PYTHONHOME`を両方とも省略すると、`python_bridge.dll`と同じフォルダーで`python3.dll`を探します。

- **仮想環境**ではベースのPythonの共有ライブラリを使います。`PYTHONBRIDGE_PATH`に仮想環境のWindowsの`Lib/site-packages`またはLinuxの`lib/python3.X/site-packages`を追加します。
- **Windows埋め込み版**では、パッケージ全体を任意のフォルダーに展開します。`PYTHONNET_PYDLL`にバージョン番号付きのDLLを指定します。標準ライブラリのZIPと`._pth`はDLLと同じ場所に残します。`PYTHONBRIDGE_PATH`を使えば`._pth`の編集は不要です。配布時はPython環境と外部モジュールをGodotのPCKの外に置きます。

### GDScriptでPython環境を設定する

最初のブリッジを作成する前に`PythonRuntime.configure()`を呼びます。パスは実ファイルの絶対パスで指定します。通常版、Conda環境、Windows埋め込み版には`home`を使います。venvやuvの仮想環境には`venv`を使います。`pyvenv.cfg`からベース環境を特定し、追加パスの後に仮想環境のsite-packagesを登録します。

```gdscript
if not PythonRuntime.configure({"venv": "C:/MyApp/.venv", "paths": ["C:/MyApp/scripts"]}):
    push_error(PythonRuntime.last_error())
    return
var py := PythonBridge.new()
```

`PythonRuntime.detect(path)`でPythonを起動せずに環境を調べられます。`valid`が偽なら`error`を確認します。ライブラリの候補が複数ある場合は、バージョン番号付きのDLLまたはlibpythonの絶対パスを`library`に指定します。明示設定はブリッジの環境変数より優先されます。`get_config()`は設定のコピーを返します。`validate()`は設定済みのパスとライブラリのヘッダーを検査します。設定に失敗しても直前の有効な設定が残ります。`is_initialized()`が真になった後に環境を切り替えるには、ゲームを再起動します。

### 実行環境を確認する

`py.runtime_info()`でブリッジのバージョン、OS、CPU、Pythonのバージョン、共有ライブラリ、インストール先、検索パスを確認できます。`py.is_initialized()`が失敗を示した場合も、`runtime_info()`を呼び出す前の`py.last_error()`が残ります。

`py.has_module("numpy")`はモジュールを検索します。実際に読み込めるかどうかは`py.import_module("numpy")`で確認します。`py.module_version("numpy")`はモジュールを読み込んでバージョンを取得します。

## 自作のPythonモジュールを読み込む

次の関数を`res://python/numbers_demo.py`に保存します。

```python
def scale(options):
    return [x * options.factor for x in options.values]
```

最初の例の`_ready()`で、Python環境の設定行を残します。その後の処理を次のコードに置き換え、1段インデントします。以降の例も、関数定義を除いてGDScriptの関数内に記述します。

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
| 同じ関数を繰り返し呼ぶ | `var fn := py.get_function("process")`で取得し、`fn.invoke([arg])`で呼び出します。 |

短いASCIIの関数名や`np.sum`のようなドット区切りの名前では、コンパイル済みの式をブリッジごとに最大16件再利用します。名前は呼び出し時に解決するため、再定義が反映されます。`py.cache_function_lookups = false`でキャッシュを解放して無効にできます。`get_function()`で取得済みのオブジェクトは元の関数を保持します。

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

### 配列をGodotの型にコピーする

コピーせずに参照するには`as_buffer()`を使います。非連続なスライスをコピーしてもよい場合は`as_contiguous_buffer()`を使います。`shape()`、`strides()`（バイト単位）、`dtype()`、`itemsize()`、`is_readonly()`で配列の情報を確認できます。次の例では、先に`py.execute("import numpy as np")`を実行します。

```gdscript
var points := py.evaluate_object("np.arange(12, dtype='float32').reshape(4,3)").as_buffer()
print(points.read_at([-1, 2]))
var vertices := points.copy_vector3()
var pixels := py.evaluate_object("np.zeros((480,640,3), dtype='uint8')").as_buffer()
var image := pixels.to_image(Image.FORMAT_RGB8)
```

`copy_vector3()`はN × 3のfloat32またはfloat64配列を受け取ります。`copy_float32()`、`copy_float64()`、`copy_int32()`、`copy_int64()`は型が一致しないと空配列を返します。2⁵³を超える整数を正確に扱うには`copy_int64()`を使います。画像はチャンネルの順序と数をフォーマットに合わせます。形式が合わない場合は`null`を返します。

## ワーカースレッドでPythonを実行する

NumPyの例で`generate()`を定義したブリッジを使います。

```gdscript
func compute(py: PythonBridge) -> PythonBuffer:
    return py.call_buffer("generate", [100000, 0.5])
```

`Thread`では`thread.start(compute.bind(py))`で実行し、`thread.wait_to_finish()`で結果を受け取ります。`WorkerThreadPool`では事前に配列を確保し、タスクごとに別の要素に結果を保存します。`wait_for_task_completion()`の後で結果を読み取ります。[スレッドテスト](demo/threads.gd)に両方の実行例があります。

同じブリッジへのPython呼び出しは順番に実行します。Pythonがグローバルインタープリターロック（GIL）を解放すると、別のブリッジで並行して処理できます。`last_error()`と`current_buffer()`は全ジョブで共有するブリッジの最新状態を返します。

`read_number()`、`read_byte()`、`write_byte()`、`copy_float32()`はGILとバッファごとのロックを使います。別のビュー、生ポインタ、GILを解放するNumPy演算からのアクセスは別途同期してください。ワーカーごとに専用の配列を用意し、受け渡し後は変更しない運用を推奨します。

### Pythonスレッドから通知を受け取る

メインスレッドで通知先を登録します。通知が届くまでブリッジを保持してください。Pythonの任意のスレッドから`on_frame(array)`を呼び出せます。次の例では`_on_frame(frame: PythonBuffer)`を定義しておきます。

```gdscript
var post := py.deferred_callable(_on_frame, PythonBridge.QUEUE_KEEP_LATEST, 1, true)
py.set_var("on_frame", post)
```

最後の引数を`true`にするとPythonの`copy.deepcopy`で引数をコピーします。配列を再利用する場合に使います。既定値の`false`では通知が届くまで元のデータを変更しないでください。Pythonからは位置引数だけを渡します。

通知先ごとにキューを作成します。既定の上限は64件です。`QUEUE_ALL`は上限でPythonの`BufferError`を発生させます。`QUEUE_KEEP_LATEST`は最新の1件だけを保持します。上限に達すると、`QUEUE_DROP_OLDEST`は最古の通知を捨て、`QUEUE_DROP_NEWEST`は新しい通知を拒否して`False`を返します。[通知のテスト](demo/deferred.gd)も参照してください。

### Pythonのログを受け取る

メインスレッドでログの受信を有効にします。Pythonのロガーは全ブリッジで共有します。ロガーの出力レベルを通過したレコードを、ハンドラーのしきい値で絞り込みます。上限を超えると最古の通知を破棄します。解除には`py.disable_logging()`を使います。シグナルの受信中は、処理中のブリッジを同期呼び出ししないでください。

```gdscript
py.log_received.connect(func(level, logger, message):
    print(level, " ", logger, " ", message)
)
py.enable_logging("processing", PythonBridge.LOG_INFO, 256)
py.execute("""
import logging
log = logging.getLogger("processing")
log.setLevel(logging.INFO)
log.info("Processed %d frames", 10)
""")
```

### Pythonジョブの完了を待つ

メインスレッドで`call_async()`を呼び出します。同じブリッジのジョブは登録順に実行します。実行中に同じブリッジを同期呼び出しすると、処理が終わるまで画面の更新が止まる場合があります。

```gdscript
py.execute("""
def process(values, *, job):
    total = 0
    for i, value in enumerate(values):
        if job.cancelled():
            return
        total += value
        job.progress((i + 1) / len(values))
    return total
""")
var task := py.call_async("process", [[1, 2, 3]], {}, true)
task.progress_changed.connect(func(fraction): print(fraction))
await task.completed
if task.is_cancelled():
    print("Cancelled")
elif task.is_success():
    print(task.result().as_int())
elif task.exception() != null:
    push_error(task.exception().traceback())
else:
    push_error(task.error_message())
```

第4引数を`true`にすると、Python関数にキーワード引数`job`を渡します。進捗は0〜1で通知します。短時間に複数の更新がある場合はまとめて通知します。メインスレッドで`task.cancel()`を呼ぶと、実行待ちの処理はスキップされます。実行中の処理は`job.cancelled()`を確認して終了してください。キャンセルすると戻り値を破棄します。ネイティブ処理の強制停止はできません。アプリケーションの終了前にジョブの完了を待ってください。

配列と辞書は登録時に複製します。共有するPythonオブジェクトとバッファは完了まで変更しないでください。シーンのオブジェクト、シグナル、GodotのCallableは渡せません。[ジョブのテスト](demo/jobs.gd)も参照してください。

### ジョブの待ち件数を制限してリソースを確認する

ブリッジごとに、実行枠1件に加えて既定で64件のジョブが待機できます。ジョブの登録前にメインスレッドで`max_pending_jobs`と`job_queue_policy`を設定します。`max_pending_jobs`を`0`にすると、待機件数に上限を設けません。`QUEUE_KEEP_LATEST`は上限の設定にかかわらず、最新の待機ジョブ1件だけを残します。

```gdscript
py.max_pending_jobs = 4
py.job_queue_policy = PythonBridge.QUEUE_DROP_OLDEST
print(py.pending_job_count(), py.dropped_job_count(), py.is_busy())
print(py.memory_stats())
```

上限に達すると、`QUEUE_ALL`は失敗したジョブを返します。`QUEUE_DROP_NEWEST`は新しいジョブを破棄し、`QUEUE_DROP_OLDEST`は最古の待機ジョブを破棄します。破棄されたジョブも`completed`を通知し、`is_dropped()`が真になります。後から待つ場合は、先に`is_completed()`を確認してください。

`memory_stats()`はブリッジごとのラッパー数、保持バイト数、待機数、破棄数を返します。同じ領域のビューが2つあれば2回分を数えます。`clear_buffer()`で現在のバッファへの参照を外し、`clear_scope()`で名前空間を置き換えます。別途保持した参照は有効です。`collect_garbage()`は共有インタープリター全体の循環参照を回収するため、処理が一時停止する場合があります。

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

## モジュールのラッパーを生成する

開発時に初期化済みの `PythonBridge` を `py` として渡します。信頼できるモジュールだけを指定し、API の変更時に再生成します。

```gdscript
var generator := PythonWrapperGenerator.new()
var path := generator.generate_module(py, "scanner", "res://generated")
if path.is_empty():
    push_error(generator.last_error)
```

基本型の注釈と単純な既定値を反映します。キーワード専用引数は宣言順に渡します。可変長引数や変換できないシグネチャには `args: Array` と `kwargs: Dictionary` を渡せます。失敗時には型の既定値を返すため、呼び出し直後に `py.last_error()` を確認してください。

次の形式で `generator.generate_config(py, "res://python_bridge.json")` を使えます。`functions` が空でなければ指定した関数だけを生成します。NumPy の ndarray 注釈は既定で `PythonBuffer` になります。`PackedVector3Array` は N × 3 の float32 または float64 座標をコピーします。形状や型が異なる場合は空配列になります。

```json
{
  "module": "scanner",
  "output": "res://generated",
  "functions": {
    "connect": {"rename": "connect_device", "parameters": {"port": "int"}, "return": "bool"},
    "get_points": {"return": "PackedVector3Array"}
  }
}
```

モジュールと関数の docstring を Godot ヘルプ用の `##` コメントに変換します。Google、NumPy、Sphinx 形式の一般的な引数説明に対応します。JSON で `documentation` を `false` にすると省略できます。

プロジェクト設定の「プラグイン」で PythonBridge を有効にし、プロジェクト → ツール → Generate Python wrappers から JSON を選択します。別プロセスで次のコマンドを実行します。JSON の `runtime` には `PythonRuntime.configure` と同じ設定を指定できます。パスは絶対パスを使います。末尾に `--check` を付けると書き込まずに比較し、差分があれば終了コードが非ゼロになります。

```sh
godot --headless --path . --script res://addons/python_bridge/generate.gd -- --config res://python_bridge.json
```

ワーカースレッドで実行できる関数に限り、上記の `get_points` の設定に `"async": true` を追加します。生成されたメソッドはメインスレッドから呼びます。ジョブの結果は `PythonObject` なので完了後に変換します。

```gdscript
var scanner := Scanner.new(py)
var job := scanner.get_points_async()
if job != null:
    await job.completed
    if job.is_success():
        var points := job.result().as_contiguous_buffer().copy_vector3()
        print(points.size())
    else:
        push_error(job.error_message())
```

### Python クラスを利用する

`classes` に利用する Python クラス名を指定し、同じコマンドで生成します。省略すると関数だけを生成します。次の例では Python の検索パスに `devices.py` を配置します。

```json
{
  "module": "devices",
  "output": "res://generated",
  "classes": ["Sensor", "Reading"]
}
```

```python
# devices.py
from dataclasses import dataclass

@dataclass(frozen=True)
class Reading:
    count: int

class Sensor:
    def __init__(self, scale: float = 1.0):
        self._scale = scale

    @property
    def scale(self) -> float:
        return self._scale

    @scale.setter
    def scale(self, value: float):
        self._scale = value

    def measure(self) -> Reading:
        return Reading(int(10 * self.scale))
```

```gdscript
var devices := Devices.new(py)
var sensor := devices.new_sensor()
sensor.scale = 2.5
var reading: Devices.Reading = sensor.measure()
print(reading.count) # 25
```

生成したファイルには入れ子の型と `new_<クラス名>()` が含まれます。モジュールとクラスが両方とも `Sensor` になる場合、モジュール側は `SensorModule` になります。静的メソッドやクラスメソッドは `Sensor.create()` なら `devices.sensor_create()` と呼びます。インスタンスではメソッド、読み取り可能なプロパティ、dataclass の公開フィールドを利用できます。読み取り専用プロパティと frozen フィールドへの書き込みはエラーになります。

引数、フィールド、戻り値に対象クラスを直接型注釈で指定すると、同じ Python オブジェクトを受け渡せます。`Self` にも対応します。元のオブジェクトには `sensor.python_object()` でアクセスできます。非同期メソッドの生成対象はモジュール関数のみです。

### 出力を保持して戻り値を変換する

モジュール関数には `"captured": true` を指定します。`functools.partial` などの呼び出し可能なオブジェクトには `converters` で変換名を付け、取得済みの `invoke_captured()` の辞書を `convert_<名前>()` に渡します。どちらも元の `result`、`stdout`、`stderr` を保持した辞書のコピーに `ok` と `value` を追加します。関数を再実行しません。失敗時は `error`、`exception`、`traceback` を確認してください。変換時の失敗では `result` に元の値が残る場合があります。

以下のモジュールを Python の検索パスに置き、JSON 設定からラッパーを生成します。GDScript の `py` は初期化済みの `PythonBridge` です。

```python
# measurements.py
from dataclasses import dataclass
from functools import partial
import sys
import numpy as np

@dataclass
class Frame:
    xyz: np.ndarray
    rgba: np.ndarray

def measure(mode: int) -> float | None:
    print("measuring")
    if mode < 0:
        print("bad input", file=sys.stderr)
        raise ValueError("negative mode")
    return None if mode == 1 else float(mode)

def pair(mode: int):
    a = Frame(np.zeros((1, 3), np.float32), np.array([1, 2, 3, 255], np.uint8))
    b = Frame(np.ones((1, 3), np.float32), a.rgba)
    return a, b, measure(mode)

def prepare(mode: int):
    return partial(pair, mode)
```

```json
{
  "module": "measurements",
  "output": "res://generated",
  "classes": ["Frame"],
  "fields": {"Frame": {"xyz": "PackedVector3Array", "rgba": "PackedByteArray"}},
  "functions": {
    "measure": {"captured": true},
    "prepare": {"return": "PythonObject"}
  },
  "converters": {"pair": "tuple[Frame, Frame, float | None]"}
}
```

```gdscript
var api := Measurements.new(py)
var zero := api.measure_captured(0)
assert(zero.ok and zero.value == 0.0)
var missing := api.measure_captured(1)
assert(missing.ok and missing.value == null)
var failed := api.measure_captured(-1)
assert(not failed.ok and failed.exception.type_name() == "ValueError")
print(failed.stderr, failed.traceback)

var work := api.prepare(1)
var execution := work.invoke_captured()
var report := api.convert_pair(execution)
if report.ok:
    var frame: Measurements.Frame = report.value[0]
    print(frame.xyz, frame.rgba, report.value[2])
else:
    push_error(report.error)
```

- `Optional[T]`、`Union[T, None]`、`T | None` は `None` を `null` として保持します。数値には `Variant` を使い、登録したクラスにはラッパーの型を残します。`value` の利用前に `ok` を確認してください。
- `fields` に指定した属性は読み取り専用です。`__init__` 内で作成した属性にも対応します。`classes` から名前を省き `fields` だけに指定すると、モジュールがクラスを公開していなくても、返されたオブジェクトを属性名で扱えます。Packed 配列はアクセスごとにコピーします。座標には N × 3 の float32 または float64、色の生バイトには uint8 を使います。
- 戻り値では固定長の `tuple[...]`（同じ長さのリストも可）、`list[T]`、`dict[str, T]` に対応します。一般の Union は Python の実行時の型名が一致する候補を選びます。`Union[list[int], list[str]]` など区別できない場合は、型注釈では `Variant` に戻し、明示設定ではエラーにします。引数のコンテナ内にあるラッパーは自動で展開しません。
- エクスポート時はアドオン内の `wrapper_conversion.gd` を含めてください。後続の呼び出し後も例外情報を保持するには、対応するネイティブライブラリを使います。

## Python オブジェクトの使い方を調べる

`is_python_class()` と `is_module()` でクラスとモジュールを判別できます。`get_members()` はプロパティの値を読み取らず、公開メンバーの名前と種類を列挙します。`get_methods()` と `get_classes()` では引数情報も取得できます。`describe()` はこれらの一覧、プロパティ、説明文、型注釈をまとめて返します。Python 側のフックが実行される場合があるため、信頼できるオブジェクトに使ってください。

インスタンスに結び付いたメソッドでは、`get_signature()` の引数一覧から `self` が省かれます。引数情報を公開していないネイティブ関数では `available` が `false` になります。型注釈と既定値は表示用の文字列です。既定値の有無は `has_default` で判定できます。説明文と型注釈だけを調べるには `get_docstring()` と `get_annotations()` が使えます。

```gdscript
var py := PythonBridge.new()
var math_module := py.import_module("math")
if math_module != null and math_module.is_module():
    var sqrt_fn := math_module.get_attr("sqrt")
    print(sqrt_fn.get_docstring())
    var sig := sqrt_fn.get_signature()
    if sig.available:
        for param in sig.parameters:
            print(param.name, " ", param.kind)
```

## Python の依存関係を確認する

`check_packages` と `check_requirements` を使う場合は、使用する Python 環境に `packaging` をインストールしてください。両メソッドは配布パッケージの情報を確認します。自動インストールは行いません。ファイルには依存関係を 1 行に 1 件ずつ記述します。バージョン条件、環境マーカー、コメントが使えます。URL、extras、pip オプションには対応していません。

`check_imports` はモジュールのコードを実行するため、信頼できるモジュール名だけを渡してください。`installed_packages()` は配布名とバージョンの辞書を返します。`diagnostics()` は既定で Python のホーム、ライブラリ、検索パスを省略します。共有前にパッケージ一覧を確認してください。ローカルでパスも調べるには `diagnostics(false)` を使います。

```gdscript
var py := PythonBridge.new()
var report := py.check_packages(["numpy>=2,<3"])
# Alternatively, use py.check_requirements("res://requirements.txt").
if report.ok:
    report = py.check_imports(["numpy"])
for problem in report.problems:
    push_error(problem.message)
print(JSON.stringify(py.diagnostics()))
```

## エラーの原因を調べる

| 症状 | 確認すること |
|---|---|
| Godotが`PythonBridge`を認識しない | アドオンとライブラリの配置を確認します。ビルド後にプロジェクトを開き直します。 |
| `Cannot load`が表示される | ライブラリの絶対パスとCPUアーキテクチャを確認します。Linuxでは信頼できるライブラリの依存関係を`ldd`で確認します。 |
| `ModuleNotFoundError`が発生する | `py.evaluate("__import__('sys').path")`で検索先を確認します。初期化前にモジュールの親フォルダーを`PYTHONBRIDGE_PATH`に追加します。 |
| 呼び出しが`null`を返す | 直後に`py.last_traceback()`を確認します。次の呼び出しでエラー情報が消えることがあります。 |

## 拡張機能をビルドする

対象のOSとCPU上でビルドします。Git、SCons、CPythonの開発用ヘッダーを用意します。WindowsではMinGW-w64、LinuxではGCCを使います。リポジトリのルートで次のコマンドを実行します。

```sh
git submodule update --init --recursive
scons
```

SConsはgodot-cpp 10.0.0-stableと拡張機能をビルドします。既定値は`api_version=4.3`と`target=template_release`です。`demo/addons/python_bridge/bin`に対象環境のライブラリを配置します。ビルドにはCPython 3.11のLimited APIを使います。`scons python=C:/Python312/python.exe`または`scons python=/usr/bin/python3.12`でヘッダーの取得元を指定できます。この設定はビルド時だけ有効です。

## テストを実行する

### Linux

Godot 4.3と4.8、`uv`を用意します。`test_abi.sh`の引数に、Godot 4.3、4.8の順でエディターのパスを指定します。

```bash
bash test_abi.sh /opt/godot/4.3/godot /opt/godot/4.8/godot
```

PRとリリースでは各環境で同じバイナリを使い、Python 3.11、3.12、3.13とNumPy 2.3.5で検証します。3環境の検証に成功すると、配布用のZIPを1つ作成します。

### Windows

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
& $godot --headless --path demo --script deferred.gd
& $godot --headless --path demo --script logging_test.gd
& $godot --headless --path demo --script jobs.gd
& $godot --headless --path demo --script threads.gd
& $godot --headless --path demo --script bench.gd
```

テスト結果に`PASS`が表示されることを確認します。ベンチマークは実行時間の中央値をマイクロ秒単位で表示します。

### Windowsで複数のPythonバージョンを検証する

Godot 4.3と4.8、`uv`を用意します。`$editors`に各バージョンのコンソール版のパスを指定します。`test_abi.ps1`はCPython 3.11、3.12、3.13とNumPy 2.3.5で同じDLLを検証します。各テストの前にDLLのSHA-256を比較します。

```powershell
$editors = @{
    '4.3' = 'C:/Godot/Godot_v4.3-stable_win64_console.exe'
    '4.8' = 'C:/Godot/Godot_v4.8-stable_win64_console.exe'
}
./test_abi.ps1 -GodotEditors $editors
```

埋め込み版のPythonも検証する場合は、各バージョンの展開先を`-Embedded`に指定します。

```powershell
./test_abi.ps1 -GodotEditors $editors -Embedded @{
    '3.11' = 'bin/embedded-3.11.9'
    '3.12' = 'bin/embedded-3.12.10'
    '3.13' = 'bin/embedded-3.13.9'
}
```

### 連続処理と関数呼び出しの計測

ビルド後にリポジトリのルートから連続処理を計測できます。NumPyを導入したPython 3.11以降を指定してください。RGB画像と最大1,000万点のXYZ座標をコピーします。ヘッドレスで上限60 FPSに設定し、通知の遅延とキュー方針による破棄数を計測します。下記はLinuxの例です。Windowsではコンソール版を除くエディター実行ファイルを指定します。

```sh
python3 tests/soak/benchmark.py --godot /opt/godot/4.8/godot --python .venv/bin/python --script stream_bench
python3 tests/soak/benchmark.py --godot /opt/godot/4.8/godot --python .venv/bin/python --script call_bench
```

`call_bench`は毎回コンパイルする場合、コンパイル済み式を再利用する場合、関数を保持する場合、256件ずつ処理する場合を比較します。出力はチェックサムを検証した9回の計測の中央値（µs/要素）です。[WindowsとLinuxの計測例](tests/soak/RESULTS.md)に、処理時間、キューでの破棄数、メモリ使用量をまとめています。

### Linux専用機で連続稼働を検証する

ビルド後に、NumPyを導入したPython 3.11以降の環境を用意します。次の例では、[systemd-inhibit](https://www.freedesktop.org/software/systemd/man/latest/systemd-inhibit.html)で試験中のスリープを抑止します。実行にはスリープを抑止する権限が必要です。

```bash
python3 tests/soak/prepare.py bin/soak-project
systemd-inhibit --what=sleep --mode=block --why="PythonBridge soak test" \
  python3 tests/soak/run.py --godot /opt/godot/4.8/godot --python .venv/bin/python \
  --project bin/soak-project --seconds 28800 --out bin/soak-8h
```

24時間試験では同じプロジェクトを使い、`--seconds 86400 --out bin/soak-24h`を指定します。試験ごとに未使用の出力先を指定し、`summary.json`の`status`で合否を確認します。

Linuxでは、[CLOCK_BOOTTIME](https://docs.python.org/ja/3.11/library/time.html#time.CLOCK_BOOTTIME)と単調時計の経過時間の差から、試験中のサスペンド時間を推定します。累計で1ミリ秒以上を検出すると、監視側は`system_suspend`で試験を不合格にします。`suspend_ms`に推定値を記録します。Windowsではこの判定を行わず、値は`null`です。

## ライセンス

PythonBridgeは[MITライセンス](LICENSE)で配布します。リリースZIPの`addons/python_bridge/`にPythonBridgeとgodot-cppのライセンスを同梱しています。
