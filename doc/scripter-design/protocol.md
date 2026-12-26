# バイナリプロトコル仕様

## 概要

nyamy ↔ nyamy-scripter 間の通信は **4 本のハンドル** で行う。

| チャネル | 方向 | 渡し方 | 内容 |
|--------|------|--------|------|
| ctrl パイプ | nyamy → scripter | 環境変数 `NYS_CTRL` (継承ハンドル番号) | CtrlStream (バイナリ) |
| cmd パイプ | scripter → nyamy | 環境変数 `NYS_CMD` (継承ハンドル番号) | CmdStream (バイナリ) |
| msg パイプ | scripter → nyamy | STARTUPINFO (stdout+stderr をマージ) | ログ出力 (テキスト) |
| NUL | — | STARTUPINFO stdin | 即 EOF |

**stdin/stdout/stderr はバイナリプロトコルに使用しない。**
これにより、scripter 実装側が `printf` / `std::cout` / `puts` 等を使っても
CmdStream を汚染しない。

共通規則 (バイナリストリーム):
- すべての整数はリトルエンディアン
- 文字列は `U16 長さ (文字数)` + `UTF-16LE 文字列` (null 終端なし)

---

## プロセス起動とハンドル継承

nyamy 側 (`ScripterManager::launchScripter()`) の処理:

```cpp
// パイプ生成。nyamy 側がサーバ端、子プロセスに渡すクライアント端のみ継承可能。
// 読み取り側 (data / msg) のサーバ端は FILE_FLAG_OVERLAPPED 付きで、これが
// reader スレッドを停止イベントで畳める根拠になる (「Quit」参照)。
createNamedPipePair(false, 16*1024, &m_hCtrlWrite, &hCtrlRead);  // ctrl
createNamedPipePair(true,  64*1024, &m_hDataRead,  &hDataWrite); // cmd (data)
createNamedPipePair(true,  16*1024, &m_hMsgRead,   &hMsgWrite);  // msg (log)
hNul = CreateFile(L"NUL", GENERIC_READ, ..., NULL, ...);  // stdin 代替 (継承不可)

// 環境変数ブロックにハンドル番号を設定
wchar_t ctrlVal[32], cmdVal[32];
swprintf_s(ctrlVal, L"%llu", (unsigned long long)(uintptr_t)hCtrlRead);
swprintf_s(cmdVal,  L"%llu", (unsigned long long)(uintptr_t)hDataWrite);
// NYS_CTRL=ctrlVal, NYS_CMD=cmdVal を先頭に持つ環境ブロックを構築 (既存 env をマージ)

// コマンドライン (ハンドル引数なし)。nyamy.ini の cmdLine が空なら既定値、
// 指定があれば ${...} を展開してそれを使う。${__SETTING_FILE__} は読み込む設定
// ファイル (nyamy-integration.md の「nyamy.ini の cmdLine と環境変数」)
cmdLineStr = L"\"" + NYamyPaths::root() + L"\\nyamy-scripter.exe\" \"" + settingFile + L"\"";

// stdin=NUL, stdout+stderr=msgパイプ
si.dwFlags    = STARTF_USESTDHANDLES | STARTF_FORCEOFFFEEDBACK;
si.hStdInput  = hNul;
si.hStdOutput = hMsgWrite;
si.hStdError  = hMsgWrite;  // 同じパイプにマージ

CreateProcess(NULL, cmdLine, NULL, NULL, TRUE,
              CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, envBlock, NULL, &si, &pi);
```

scripter 側 (`nys_start()` 内) の処理:

```cpp
// 環境変数 NYS_CTRL / NYS_CMD からハンドルを復元
wchar_t buf[32];
GetEnvironmentVariableW(L"NYS_CTRL", buf, 32);
HANDLE hCtrlRead  = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(wcstoull(buf, nullptr, 10)));
GetEnvironmentVariableW(L"NYS_CMD", buf, 32);
HANDLE hDataWrite = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(wcstoull(buf, nullptr, 10)));

// stdout / stderr はバイナリ。ログは logLine() が UTF-8 で書く (msg パイプ参照)
_setmode(_fileno(stdout), _O_BINARY);
_setmode(_fileno(stderr), _O_BINARY);

// 継承ハンドルを streambuf でラップ
PipeReadStreambuf  ctrlBuf(hCtrlRead);
PipeWriteStreambuf dataBuf(hDataWrite);
std::istream ctrlStream(&ctrlBuf);
std::ostream dataStream(&dataBuf);

CtrlStreamReader ctrlReader(ctrlStream);
CmdStreamWriter  dataWriter(dataStream);
// ... CtrlStream ループ
```

---

## msg パイプ (ログ)

scripter の stdout と stderr を 1 本のパイプにマージして nyamy がログとして受信する。
**UTF-8 のテキストで、1 行 1 メッセージ**。

```
{Lev}|本文\n
```

- `{Lev}` は `E` / `W` / `I` / `D` の 1 文字 (`logLevelChar()`)。nyamy 側はこのタグを剥がしてレベルに戻し、`[scripter] ` を付けて自分のログへ流す
- **タグの無い行は info 扱い**。ユーザースクリプトの素の `puts` や mruby ランタイムの出力がこれにあたる
- scripter 側は stdout / stderr とも `_O_BINARY`。出力は `logLine()` が `fwrite()` で行う (`std::wcerr` は使わない)
- 本文に改行が含まれる場合は `nysLogUtf8()` が行ごとに分割し、各行にタグを付ける (mruby のバックトレースが該当)
- nyamy 側は `PipeReadStreambuf` + `std::getline` で 1 行ずつ読む。末尾の `\r` は落とす
- **フィルタは両側で効く。** scripter は閾値を通らないメッセージをそもそも書かないが、`SetLogLevel` を受け取る前に書かれた行は既に流れているので、nyamy 側でもレベルでもう一度絞る

---

## CtrlStream (nyamy → scripter)

### 現在の実装

| コマンド | ID | 状態 |
|---------|-----|------|
| Start | 0x01 | 使用中 (設定名/パス・シンボルセット・ログ閾値の送信、起動時) |
| ExecUserFunc | 0x02 | 使用中 (ユーザー定義関数呼び出し) |
| SetLogLevel | 0x03 | 使用中 (「詳細」チェックの切り替え時) |
| Quit | 0xFF | 使用中 |

### コマンド ID (現状)

```cpp
enum class CtrlId : uint8_t {
    Start        = 0x01,  ///< (Re)compile with the given symbols; sent on every scripter startup
    ExecUserFunc = 0x02,  ///< Engine -> scripter: invoke user-defined function
    SetLogLevel  = 0x03,  ///< New log threshold (one LogLevel byte); sent when "detail" is toggled
    Quit         = 0xFF,  ///< Terminate scripter
};
```

### Start (0x01)

```
[0x01]
[config_name : String]
[config_path : String]
[n_syms      : U16]
[sym0        : String]
...
[symN        : String]
[log_level   : U8]
```

`log_level` は `LogLevel` の値 (`0`=Error / `1`=Warn / `2`=Info / `3`=Debug)。scripter はこれを「nyamy 側の閾値」として記録する (`nysSetLogLevelFromNyamy()`、[c-api.md](c-api.md))。

### ExecUserFunc (0x02)

```
[0x02]
[func_name : String]
[n_args    : U16]
[arg0      : FuncArg]
...
[argN      : FuncArg]
[context   : TriggerInfo]
```

### SetLogLevel (0x03)

```
[0x03]
[log_level : U8]
```

ログダイアログの「詳細」チェックが切り替わったときに送られる。scripter 側は nyamy 側の閾値だけを更新し、スクリプトが `nys_set_log_level()` で設定した閾値はそのまま残る (出力判定は厳しいほうが効く)。

scripter のログの大半はロード時に出るが、ロードは Start 直後の一度きりなので、**このコマンドだけでは読み込み時の debug は出てこない**。見るにはリロードが要る。自動リロードも案内メッセージも出さない方針。

### Quit (0xFF)

```
[0xFF]
```

**確実な停止信号は Quit バイトではなく ctrl パイプの EOF である。** ctrl パイプは
drop-on-full モード (`PIPE_NOWAIT`) で運用しているため Quit バイトは捨てられうる
(捨てるときは全バイト捨てるので、切り詰めたメッセージは残らない)。書けなかった
場合は握りつぶさずログに出す。いずれにせよ直後の `CloseHandle` による EOF が届く
ので、停止そのものは保証される。Quit バイトはその前倒し通知という位置づけ。

停止は次の 3 段構えで、時間の大小関係は `ctrl_stream.h` の定数に一元化され
`static_assert` で固定されている。

| 段 | 主体 | 猶予 | 手段 |
|---|---|---|---|
| 1 | scripter の script スレッド | — | Quit ジョブを取り出して `on_quit` → 正常終了 |
| 2 | scripter の ctrl スレッド | `kScripterQuitTimeoutMillisec` (3000 ms) | `TerminateProcess(GetCurrentProcess())` で自決 (終了コード 2) |
| 3 | nyamy の `ScripterManager::forceStop()` | `kScripterQuitGraceMillisec` (5000 ms) | `TerminateProcess` + `kScripterKillWaitMillisec` (2000 ms) 待ち |

段 2 が要るのは、走り続けるスクリプトを中断する手段が存在しないため。mruby には
実行中の VM に割り込む口がコンパイルオプション無しでは無く、ブロッキング呼び出しに
至っては中断点自体が無い。プロセスを殺すことだけが停止手段であり、**nyamy が先に
落ちた場合に暴走スクリプトを抱えたプロセスが取り残されるのを防ぐ**のがこの段の役目。

段 3 が残るのは、自決できない相手がいるため: ini の `cmdLine` で差し替えた別実装、
ctrl スレッドが立つ前に固まったプロセス、エラーダイアログで生き残ったプロセスなど。

**nyamy の reader スレッドの停止は、この 3 段構えとは独立している。** data / msg
パイプの nyamy 側ハンドルは overlapped なので、`stopReaders()` の停止イベントで
保留中の読み取りを畳める。scripter が生きていようと固まっていようと関係ない。

段 2 の猶予は `nys_set_quit_timeout()` で設定する。既定は 0 (無効 = 無期限に待つ)
で、プロセス内ホスト (テストハーネス) が道連れにされないようにしてある。

### シンボルの渡し方

設定の再読み込みはプロセス再起動方式で実装済みだが、シンボルは引き続き `Start (0x01)` で渡す。scripter の `-D` オプション (`nys_add_default_symbol()`) は、Start が運ぶシンボルに上乗せするもので、Start を置き換えるものではない。

### TriggerInfo バイナリレイアウト

`TriggerInfo` のバイナリシリアライズ形式は `ctrl_stream_writer.cpp` / `ctrl_stream_reader.cpp` を参照。

---

## CmdStream (scripter → nyamy)

### 現在の実装

CmdStream のコマンドは用途で 2 系統に分かれる (ID 定義は下記 enum を参照)。

| 系統 | コマンド | 用途 |
|------|---------|------|
| 設定構築 | `Reset` / `RegKeySeq` / `Def*` / `Assign*` / `EndKeymap` / `Commit` | on_load_setting で構築した設定を Engine へ送出 |
| ランタイム | `ExecKeySeq` (0x02) | `nys_exec_keyseq` による adhoc キーシーケンス実行要求 |

**設定定義ブロック**: 設定構築コマンドは `Reset` (0xFE) で開始し `Commit` (0xFF) で
完了する。consumer (CmdProcessor) は `Reset` で新しい Setting の構築を開始し
(構築途中の Setting があれば破棄)、`Commit` で参照解決を行って完成させる。
keyseq の内容と substitute の解決は `Commit` 受信時まで遅延されるため、
ブロック内のキー定義・keyseq・keymap の順序は不問 (keyseq を index で参照する
コマンドより先に対応する `RegKeySeq` を送る必要があるのみ)。
エラー発生時は `Commit` を書かずに終了し、次のブロックの `Reset` が
書き残しを破棄する。`ExecKeySeq` は最後に `Commit` された Setting に対して動作する。

### コマンド ID

```cpp
enum class CmdId : uint8_t {
    RegKeySeq   = 0x01,
    ExecKeySeq  = 0x02,
    DefKey      = 0x10,
    DefMod      = 0x11,
    DefSync     = 0x12,
    DefAlias    = 0x13,
    DefSubst    = 0x14,
    DefOption   = 0x15,
    DefSymbol   = 0x16,
    DefKeymap   = 0x20,
    AssignKey   = 0x21,
    AssignEvent = 0x23,
    AssignMod   = 0x24,
    // 0x22 は将来の Assign* 用に空けてある
    EndKeymap   = 0x25,
    // 0x26 は空き
    Reset       = 0xFE,
    Commit      = 0xFF,
};
```

`DefKeymap` は先頭に `scope` (`CmdKeymapScope`、U8) を持ち、キーマップの宣言とは別に、以後の割り当ての行き先 (現在のキーマップ) をどうするかを指定する。

| scope | 値 | 現在のキーマップ | 送出元 |
|---|---|---|---|
| `Declare` | 0 | 動かさない (宣言だけ) | ブロック無しの `keymap` / `window` (Ruby DSL) |
| `Enter` | 1 | このキーマップにする。戻らない | `.mayu` コンパイラ |
| `Block` | 2 | 今のキーマップを退避して、このキーマップにする | ブロック付きの `keymap` / `window` (Ruby DSL) |

`EndKeymap` はペイロードを持たず、直近の `Block` の `DefKeymap` を閉じて、退避したキーマップに戻す。ブロックの後に書いた割り当てが、ブロックのキーマップに吸い込まれないようにするためのもの。消費側は退避先をスタックで保持し、`Reset` でクリアする。対応しない `EndKeymap` はエラーログを出して無視する。

---

## プロセスライフサイクル

### 起動シーケンス (実装済み)

```mermaid
sequenceDiagram
    participant nyamy
    participant scripter as nyamy-scripter

    nyamy->>scripter: CreateProcess("nyamy-scripter.exe",<br/>stdin=NUL, stdout+stderr=msgPipe,<br/>env: NYS_CTRL=N, NYS_CMD=M)
    Note right of scripter: 1. env から NYS_CTRL/NYS_CMD を取得
    nyamy->>scripter: CtrlStream: Start(configName, configPath, syms)
    Note right of scripter: 2. on_load_setting (.mayu コンパイル or スクリプト実行)
    scripter->>nyamy: Reset (0xFE)
    scripter->>nyamy: CmdStream (all cmds)
    scripter->>nyamy: Commit (0xFF)
    Note right of scripter: 3. CtrlStream 待ちループ
    nyamy->>scripter: ExecUserFunc (0x02)
    scripter->>nyamy: ExecKeySeq (0x02)
    nyamy->>scripter: CtrlStream: Quit (0xFF)
    Note right of scripter: 4. 終了
```

### 設定再読み込み (実装済み、プロセス再起動方式)

再読み込みは `mayu.cpp load()` → `ScripterManager::start()` → `launchScripter()` で
行う。`launchScripter()` は既存プロセスを終了させ、**パイプ3本とデータ受信スレッド
(CmdProcessor を含む) もすべて作り直す**。パイプの再利用はない。

```mermaid
sequenceDiagram
    participant nyamy
    participant old as scripter (旧)
    participant new as scripter (新)

    nyamy->>old: CtrlStream: Quit 送信 + ctrl パイプをクローズ
    old-->>nyamy: 終了 (走り続けていれば 3 秒後に自決)
    nyamy->>nyamy: forceStop(5000) — reader を停止イベントで畳み、<br/>プロセスの停止を確認 (最終手段は TerminateProcess)
    nyamy->>nyamy: closeHandles
    nyamy->>new: CreateProcess (新パイプ + 新 CmdProcessor)
    nyamy->>new: CtrlStream: Start(syms)
    new->>nyamy: Reset (0xFE) + CmdStream + Commit (0xFF)
```

`launchScripter()` は `std::async` のタスク上で動き、そのタスクは
`~ScripterManager` から待たれる。ここでの待ちが無期限だと UI スレッドが
巻き添えでハングするため、`forceStop()` による有界の待ちにしてある。

補足: `nys_start()` のループは同一プロセスへの複数回 Start も処理できる
(consumer 側も Reset ごとに新しい Setting の構築を開始するため成立する)。
本番の再読み込みはプロセス再起動方式であり、この経路はテストハーネス
(`buildSetting(..., loadCount)`) が使用する。
