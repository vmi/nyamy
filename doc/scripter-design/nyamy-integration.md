# nyamy 側の仕様

scripter を起動・制御する nyamy 側 (`ScripterManager`) の仕様。バイナリプロトコルの詳細は [protocol.md](protocol.md) を参照。

## パイプ構成

```
旧: stdin=CtrlStream, stdout=CmdStream, stderr=ログ
新: stdin=NUL, stdout+stderr=msgパイプ(マージ), 環境変数 NYS_CTRL でCtrlStream, NYS_CMD でCmdStream
```

scripter の stdin は NUL デバイス (即 EOF)。CtrlStream / CmdStream は
継承ハンドルの番号を環境変数 `NYS_CTRL` / `NYS_CMD` で渡す。
これにより scripter 実装が `printf` / `std::cout` 等を使っても CmdStream を汚染しない。

### `pipe_streambuf.h`

`PipeWriteStreambuf` / `PipeReadStreambuf` を `pipe_streambuf.h` に集約し、
`scripter_manager.cpp` と `nyamy_scripter.cpp` の両方から使う。
`PipeReadStreambuf` は停止イベントを受け取れ、overlapped のハンドルなら保留中の読み取りをそのイベントで畳める。

## `ScripterManager` インターフェース

```cpp
class ScripterManager
{
public:
    ScripterManager(womsgstream *i_log, HWND i_hwndNotify);
    ~ScripterManager();

    // 旧プロセスを止めてから新しいプロセスを起動し、Start を送る (非同期)
    bool start(const wstringi &configName, const wstringi &configPath,
               const Symbols &syms, LogLevel logLevel);
    void setLogLevel(LogLevel logLevel); // CtrlStream: SetLogLevel 送信 (「詳細」の切り替え)

    void sendQuit();                     // Quit 送信 + ctrl パイプ close (idempotent)
    void stopReaders();                  // reader の読み取りを畳む (idempotent)
    DWORD collectHandles(HANDLE*, DWORD); // WaitForMultipleObjects 用
    void closeHandles();

    // reader を止め、プロセスの停止を待つ。i_graceMillisec 待っても残っていれば
    // TerminateProcess し、さらに kScripterKillWaitMillisec 待つ。
    void forceStop(DWORD i_graceMillisec);
    // 非同期の start() の完了を待つ (待たないとハンドルが足下で変わる)
    void waitForPendingStart();

    using ExecKeySeqCallback = std::function<void(AdHocKeySeq)>;
    void setExecKeySeqCallback(ExecKeySeqCallback cb);  // ExecKeySeq 受信コールバック設定

    void execUserFunc(const wstringi &name,             // CtrlStream: ExecUserFunc 送信
                      const std::vector<FuncArg> &args,
                      const TriggerInfo &ctx);

    static constexpr UINT WM_ScripterSettingReady = WM_APP + 120;

    // 完成した Setting の受け渡し (reader スレッド → UI スレッド)
    static void setPendingSetting(std::shared_ptr<Setting> i_setting);
    static std::shared_ptr<Setting> takePendingSetting();
    static void clearPendingSetting();

private:
    HANDLE m_hCtrlWrite;    ///< nyamy -> scripter (CtrlStream, non-stdio)
    HANDLE m_hDataRead;     ///< scripter -> nyamy (CmdStream, non-stdio)
    HANDLE m_hMsgRead;      ///< scripter stdout+stderr -> nyamy (log, merged)
    HANDLE m_hScripterProcess;
    HANDLE m_hDataThread;
    HANDLE m_hMsgThread;
    HANDLE m_hReaderStop;   ///< 上記 2 本の読み取りを畳む停止イベント
    // ...
};
```

`start()` は `std::async` のタスク上で `launchScripter()` を動かす。`launchScripter()` は既存のプロセスを止め (Quit + ctrl パイプのクローズ → `forceStop()`)、パイプ 3 本と reader スレッドを作り直してから新しいプロセスを起動し、CtrlStream の Start コマンド (0x01) で設定名・パス・シンボルセット・ログ閾値を送る。設定の再読み込みもこの経路で、**再読み込みは scripter プロセスの再起動**である。

scripter は受信後に設定を読み込み、CmdStream (cmd パイプ) を返す。data スレッドの `CmdProcessor` が `Commit` で Setting を完成させると、`setPendingSetting()` で預けて `WM_ScripterSettingReady` を通知し、UI スレッドが `takePendingSetting()` で受け取って Engine に渡す。

`execUserFunc(name, args, ctx)` は CtrlStream の ExecUserFunc コマンド (0x02) を送信する。
scripter 側は受信後に `on_exec_user_func` コールバックを呼び出す。
scripter が `nys_exec_keyseq()` を呼ぶと CmdStream の ExecKeySeq (0x02) が返り、
`setExecKeySeqCallback` で登録したコールバックが呼ばれる。
Engine 側の起点は `&ExecUserFunc` (`Engine::funcExecUserFunc()`) で、`TriggerInfo` もそこで組み立てる。

`m_hMsgRead` は scripter の stdout+stderr をマージした msg パイプ。
`msgThread` / `runMsgReader()` が `PipeReadStreambuf` + `std::getline` で UTF-8 の行を読み、
レベルのタグを剥がして `[scripter] ` を付け、nyamy のログへ流す ([protocol.md の msg パイプ](protocol.md#msg-パイプ-ログ))。

## 起動コマンドラインと環境ブロック

`NYS_CTRL` / `NYS_CMD` を先頭に持つ環境ブロックを構築し、子プロセスに継承させる。
コマンドライン自体にはハンドル番号を含まない。

```cpp
wchar_t ctrlVal[32], cmdVal[32];
swprintf_s(ctrlVal, L"%llu", (unsigned long long)(uintptr_t)hCtrlRead);
swprintf_s(cmdVal,  L"%llu", (unsigned long long)(uintptr_t)hDataWrite);
// NYS_CTRL + NYS_CMD を先頭に持つ環境ブロックを作成 (既存 env をマージ。
// HOME が未定義なら %USERPROFILE% 相当の値を補う)

// nyamy.ini の cmdLine があれば ${...} を展開して使い、無ければ既定値
// (buildScripterCmdLine()。パイプを作る前に組み立て、使えなければ起動しない)
cmdLineStr = L"\"" + NYamyPaths::root() + L"\\nyamy-scripter.exe\" \"" + settingFile + L"\"";

si.dwFlags    = STARTF_USESTDHANDLES | STARTF_FORCEOFFFEEDBACK;
si.hStdInput  = hNul;      // NUL (即 EOF)
si.hStdOutput = hMsgWrite; // ログパイプ
si.hStdError  = hMsgWrite; // 同じパイプにマージ

CreateProcess(NULL, cmdLine, NULL, NULL, TRUE /*bInheritHandles*/,
              CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, envBlock, ...);
```

シンボルはコマンドラインではなく Start コマンドで渡す。`cmdLine` に書いた `-D` は、それに上乗せされる。

## CtrlStream の実装

`ctrl_stream.h`、`ctrl_stream_writer.cpp/h`、`scripter/ctrl_stream_reader.cpp/h`。

```cpp
// ctrl_stream.h
enum class CtrlId : uint8_t {
    Start        = 0x01,  ///< (Re)compile with the given symbols; sent on every scripter startup
    ExecUserFunc = 0x02,  ///< Engine -> scripter: invoke user-defined function
    SetLogLevel  = 0x03,  ///< New log threshold (one LogLevel byte); sent when "detail" is toggled
    Quit         = 0xFF,  ///< Terminate scripter
};
```

```cpp
// ctrl_stream_writer.h (nyamy 側)
class CtrlStreamWriter {
public:
    explicit CtrlStreamWriter(std::ostream &out);
    void writeStart(const wstringi &configName, const wstringi &configPath,
                    const Symbols &syms, LogLevel logLevel);
    void writeSetLogLevel(LogLevel logLevel);
    void writeQuit();
    void writeExecUserFunc(const wstringi &funcName,
                           const std::vector<FuncArg> &args,
                           const TriggerInfo &ctx);
};
```

```cpp
// scripter/ctrl_stream_reader.h (scripter 側)
class CtrlStreamReader {
public:
    explicit CtrlStreamReader(std::istream &in);
    bool readNext(CtrlId &ctrlId);
    CtrlArgsStart readStart();
    CtrlArgsExecUserFunc readExecUserFunc();
    LogLevel readSetLogLevel();
};
```

## nyamy.ini の cmdLine と環境変数

```ini
[nyamy]
; メニューの項目のファイル名欄が空のときに読み込む設定ファイル (省略時: dot.mayu.rb)
defaultSettingFile=dot.mayu.rb
; scripter の起動コマンドライン全体 (実行ファイル + 引数)
; 省略時: "${NYAMY_ROOT}\nyamy-scripter.exe" "${__SETTING_FILE__}"
; ${VAR}: 環境変数展開 (未定義の変数は空に展開され、警告がログに出る)
; ${__NAME__}: 予約名。環境変数は参照しない
; 両端の引用符の組は IniFile が取り除くので、中で " を使うなら全体を ' で囲む
cmdLine='"${NYAMY_ROOT}\nyamy-scripter.exe" "${__SETTING_FILE__}"'
```

展開は `cmdline_vars.cpp` の `buildScripterCmdLine()` で、1 パスで行う (置き換えた値をもう一度展開しない)。

- `__` で始まって `__` で終わる名前は予約名で、間の文字を問わず環境変数を参照しない。大文字小文字を区別し、定義できるのは `__UPPER_SNAKE_CASE__` の形だけ。未定義の予約名は空に展開して警告する。
- 定義されている予約名は `${__SETTING_FILE__}` だけ。値は、メニューの項目のファイル名欄 (Start の `configPath` と同じ値)、空なら `defaultSettingFile`、それも無ければ `dot.mayu.rb`。この値の中の `${VAR}` は先に環境変数で展開し、予約名は書けない (空にして警告)。
- 値は自動では引用符で囲まない (利用者が囲んだときに二重にならないように)。値に `"` があればコマンドラインが壊れるので、scripter を起動せずエラーをログに出す。
- `cmdLine` に `${__SETTING_FILE__}` が無ければファイル名欄は使われないので、欄に値があれば警告する (設定ファイル名を直接書いた古い `nyamy.ini`)。
- `${HOME}` は環境ではなく、子の環境ブロックに載せるのと同じ値 (下記) に展開する。

Start の `configPath` は、`nys_resolve_config_path(NULL, ...)` で設定ファイルを探させる自作のホスト向けに、そのまま渡している。

nyamy は起動時に以下の 3 つを自身のプロセス環境に設定するので、scripter は
通常の継承で受け取る (C API では `nys_paths_root()` / `_home()` / `_config()`)。
既に設定済みの値があればそれを尊重するため、別インスタンスを外から別ツリーに
向けられる。値に末尾のセパレータは付かない。

| 環境変数 | 既定値 |
|---|---|
| `NYAMY_ROOT` | `nyamy.exe` のあるディレクトリ |
| `NYAMY_HOME` | `%LOCALAPPDATA%\NYamy` |
| `NYAMY_CONFIG` | `%NYAMY_HOME%\Config` |

scripter は起動スクリプトを引数で受け取る (既定を持たない)。引数が無い場合は
使用法を stderr に出して終了コード 2 で終了する。
