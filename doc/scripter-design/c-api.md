# DLL 公開 C API 仕様

FFI/mrubyで使用する他言語インターフェースの仕様。

- FFIとしてなるべく追加コード量が少なくなるようなAPIを規定する。
- 文字列は NUL終端のUTF-8(BOM無し)とする。(ライブラリ内部で wchar_t に変換する)

### ファイル: `scripter/nyamy_scripter.h`

Scripter API 一覧を以下に示す。

```c
// std::vector<NYsFuncArg> に対するラッパー (不透明型; 内部型 NYsFuncArg は nys_types.h に定義)
typedef struct NYsFuncArgs NYsFuncArgs;

// std::vector<std::string> (UTF-8) に対するラッパー (不透明型)
typedef struct NYsStrs NYsStrs;

// 引数要素の型タグ
typedef enum NYsType {
    NYsType_Error        = -1,
	NYsType_String       = 0,
	NYsType_Number       = 1,
	NYsType_Regexp       = 2,
	NYsType_KeySeqIdx    = 3,
	NYsType_ModifierSpec = 4,
	NYsType_TokenSeq     = 5,
} NYsType;

// 書き込み用 NYsFuncArgs の作成。コールバック関数から戻った段階で全て解放される。
NYS_API NYsFuncArgs* nys_func_args_new(void);
// 文字列配列の作成。コールバック関数から戻った段階で全て解放される。
NYS_API NYsStrs* nys_strs_new(void);

// std::vector<...> の長さ
NYS_API int nys_func_args_length(const NYsFuncArgs* fas);
NYS_API int nys_strs_length(const NYsStrs *ss);

// NYsType_String: *p_value is const char*, *p_length is count of bytes (not include the end of NUL).
// (This lifetime same as NYsFuncArgs*)
// NYsType_Number: *p_value is number (int32_t)
// NYsType_Regexp: *p_value is const char*, *p_length is count of bytes (not include the end of NUL).
// (This lifetime same as NYsFuncArgs*)
// NYsType_KeySeqIdx: *p_value is number (uint32_t)
// NYsType_ModifierSpec: *p_value is modifier bitmask (uint64_t), *p_length is dontcare bitmask (uint64_t).
// NYsType_TokenSeq: *p_value is const NYsStrs*, *p_length is length of string array (same as nys_strs_length(*p_value)).
NYS_API NYsType nys_func_args_get(const NYsFuncArgs* fas, int idx, int64_t* p_value, int64_t* p_length);
NYS_API bool nys_strs_get(const NYsStrs* ss, int idx, const char** p_value, size_t* p_length);

// nys_***_get と対称。type に応じた value/length の解釈は nys_***_get のコメントと同じ。
NYS_API bool nys_func_args_push(NYsFuncArgs* fas, NYsType type, int64_t value, int64_t length);
NYS_API bool nys_strs_push(NYsStrs* ss, const char* value, size_t length);

// 設定ロードが要求されたときに呼び出されるコールバック
// exeCtx: nys_start() に渡した呼び出し元コンテキストポインタ
typedef bool (*nys_on_load_setting)(void* exeCtx);

// Engine側で &ExecUserFunc() が実行されたときに呼び出されるコールバック
// exeCtx: nys_start() に渡した呼び出し元コンテキストポインタ
// args: Engine が ExecUserFunc コマンドとともに送った引数列
typedef void (*nys_on_exec_user_func)(void*             /* exeCtx */,
                                     const char*       /* user_func_name */,
                                     const NYsFuncArgs* /* args */);

// コールバックテーブル。on_quit は省略可 (NULL 可)
typedef struct NYsCallbacks {
    bool (*on_load_setting)(void* exeCtx);
    void (*on_quit)(void* exeCtx);          // Quit / Reload 直前に呼ばれる (省略可)
} NYsCallbacks;

// scripterのメインループを開始。以下の場合、処理を終了する
// - Engineから終了コマンドを受信した場合、または ctrl パイプが EOF になった場合 (返り値: 0)
// - callbacks が不正、または環境変数 NYS_CTRL / NYS_CMD からパイプを得られない場合 (返り値: 1)
// on_load_setting() が false を返しても終了しない (その回の設定を捨てて次のコマンドを待つ)
// callbacks: コールバックテーブル (on_load_setting は必須)
// exeCtx:   各コールバックに透過的に渡される呼び出し元コンテキストポインタ
// コールバックは呼び出し元スレッドで実行され、ctrl ストリームの読み出しは
// 専用スレッドが行う (実行中でも Quit を観測できるようにするため)
NYS_API int nys_start(const NYsCallbacks* callbacks, void* exeCtx);

// Quit (または ctrl パイプの EOF) 観測後、実行中のコールバックの完了を待つ時間 [ms]。
// タイムアウトするとプロセスを強制終了する (走り続けるスクリプトは中断できず、
// nyamy 側の reader スレッドは本プロセスが書き込み端を閉じるまで解放されないため)。
// 既定は 0 = 無期限に待つ。プロセス内ホストが道連れにされないようにするための既定値で、
// nyamy が起動する scripter は kScripterQuitTimeoutMillisec (ctrl_stream.h) を渡す。
// nys_start() の前に呼ぶこと。
NYS_API void nys_set_quit_timeout(uint32_t millisec);

// Start コマンドが運ぶシンボル集合に上乗せするシンボルを登録する (-D オプションの実体)。
// nys_start() の前に呼ぶこと。Start のたびに再適用されるのでリロードしても残り、
// on_load_setting より前に確定する。冪等。
NYS_API bool nys_add_default_symbol(const char* name);

// バージョン確認 (FFI 利用時の互換性検証用)
// NYamy が 0.9.x の間は NYamy 本体と同じ値。1.0.0 リリース時に 1.0.0 で固定し、
// 以後は本 C API が変わったときだけ動かす。
NYS_API uint32_t nys_version(void);

// 各項目設定。on_load_setting内で下記APIを呼び出して設定情報を構築する。
// on_load_setting終了時までキューイングしておき、trueが返却されたらEngineにCmdCommitとともに送信される。
// falseが返却されたら、キューを破棄してその旨をログに出す。Engine へは何も送らない (現在の設定がそのまま残る)。

// nys_reg_keyseq() に渡すアクションのモディファイア文脈
// キーシーケンスの右辺は基本モディファイアと U- / D- だけを持てる。
// 名前付きキーシーケンスの定義と置換先は、ASSIGN 系 (R-, NL-, M0-, L0- など) も持てる。
enum {
	NYS_MODCTX_KEYSEQ = 0,		// key / event の割り当ての右辺
	NYS_MODCTX_ASSIGN = 1,		// 名前付きキーシーケンスの定義、置換先
};

// キーシーケンスを登録し、割り当てられたインデックスを返す。失敗した場合は -1 を返す。
// name が指定されており、同名のキーシーケンスが既に登録済みの場合は内容を上書きして既存のインデックスを返す。
// 登録されたキーシーケンスはプロセス終了時まで保持される。
// name: キーシーケンス名 (NULL で匿名。空文字列不可)
// actions: キーシーケンスの内容をmayu構文で記述した文字列 (例: "A B C", "&BeginningOfLine", "$otherseq")
// context: NYS_MODCTX_* のいずれか
NYS_API int nys_reg_keyseq(const char* name, const char* actions, int context);

// def key ... 相当
// names: キー名のNYsStrs(全ての要素は文字列であること) (複数のエイリアス名を含む)
// scan_codes: スキャンコード文字列のNYsStrs(全ての要素は文字列であること) (例: "0x1c", "E0-0x1c", "E1-0x1d")
NYS_API bool nys_def_key(const NYsStrs* names, const NYsStrs* scancodes);

// def mod ... 相当
// modifier_name: モディファイア名 (例: "Shift", "Control")
// key_names: このモディファイアに対応するキー名のNYsStrs(全ての要素は文字列であること)
NYS_API bool nys_def_mod(const char* modifier_name, const NYsStrs* key_names);

// def sync ... 相当
// scan_codes: 同期キーのスキャンコード文字列のNYsStrs(全ての要素は文字列であること) (例: "E1-0x1d", "0x45")
NYS_API bool nys_def_sync(const NYsStrs* scan_codes);

// def alias ... 相当
// alias_name: エイリアス名, key_name: 元のキー名
NYS_API bool nys_def_alias(const char* alias_name, const char* key_name);

// def subst ... 相当
// lhs_mod_keys: 変換元の修飾キー文字列のNYsStrs(全ての要素は文字列であること) (例: "*-LButton")
// rhs_keyseq_idx: 変換先キーシーケンスのインデックス (nys_reg_keyseqで取得)
NYS_API bool nys_def_subst(const NYsStrs* lhs_mod_keys, int rhs_keyseq_idx);

// def option ... 相当
// option_name: オプション名 (例: "KL-", "delay-of !!!", "mouse-event", "drag-threshold", "nls-keys")
// value: 値文字列 (例: "true", "500")
NYS_API bool nys_def_option(const char* option_name, const char* value);


// キーマップの定義が、現在のキーマップ (以後の割り当ての行き先) をどうするか
// キーマップの宣言と、以後の割り当ての行き先の選択は別の判断である。
// .mayu は入ったまま戻らず、Ruby DSL の keymap / window はブロック無しなら宣言だけ、ブロック付きならブロックを開く。
typedef enum NYsKeymapScope {
	NYsKeymapScope_Declare = 0,	// 宣言だけ。現在のキーマップは動かない
	NYsKeymapScope_Enter   = 1,	// 宣言して現在のキーマップにする。戻らない (.mayu)
	NYsKeymapScope_Block   = 2,	// 宣言して、nys_end_keymap() まで現在のキーマップにする
} NYsKeymapScope;

// keymap, keymap2, window 相当
// scope: NYsKeymapScope のいずれか
// keyword: "keymap", "keymap2", "window" のいずれか
// name: キーマップ名
// window_class: ウィンドウクラス名の正規表現 (window以外は NULL)
// window_title: ウィンドウタイトルの正規表現 (使わなければ NULL)
// op: "&&", "||", または NULL (既定は "&&")
// parent_name: 親キーマップ名 (なければ NULL)
// default_keyseq_idx: デフォルトキーシーケンスのインデックス (-1 はなし)
NYS_API bool nys_def_keymap(NYsKeymapScope scope,
                            const char* keyword, const char* name,
                            const char* window_class, const char* window_title,
                            const char* op, const char* parent_name,
                            int default_keyseq_idx);

// nys_def_keymap(NYsKeymapScope_Block, ...) で開いたキーマップを閉じ、
// ブロックに入ったときのキーマップに戻す (ブロックの後に続く割り当てがブロックに吸い込まれないようにする)
NYS_API bool nys_end_keymap(void);

// key KEY = ... 相当
// lhs_mod_keys: 左辺の修飾キー文字列のNYsStrs(全ての要素は文字列であること) (例: "A", "S-A", "~S-A")
// rhs_keyseq_idx: 右辺キーシーケンスのインデックス
NYS_API bool nys_assign_key(const NYsStrs* lhs_mod_keys, int rhs_keyseq_idx);

// event EVENT = ... 相当
// event_name: イベント名 (例: "before-key-down", "after-key-up", "prefixed")
// rhs_keyseq_idx: 右辺キーシーケンスのインデックス
NYS_API bool nys_assign_event(const char* event_name, int rhs_keyseq_idx);

// mod MOD = ... 相当
// prefixes: prefix のアサインモード + 修飾子名 ("!Shift", "!!!Ctrl" など) のNYsStrs(全ての要素は文字列であること)
//           (なければ NULL)
// modifier_name: モディファイア名 (例: "Shift")
// op: 代入演算子 "=", "+=", "-=" のいずれか
// keys: キー名のNYsStrs(全ての要素は文字列であること)。
//       アサインモード接頭辞付き可 (例: "LShift", "!LShift", "!!RShift", "!!!CapsLock")
NYS_API bool nys_assign_mod(const NYsStrs* prefixes, const char* modifier_name, const char* op, const NYsStrs* keys);

// 登録したキーシーケンスのインデックスを取得する。未登録の場合は -1 を返す
NYS_API int nys_get_keyseq_idx(const char* name);

// ユーザー定義関数を登録する。Engine から &ExecUserFunc(func_name) が実行されると
// 登録したハンドラが呼ばれる。Engine から送られた引数は on_exec_user_func の args に入る。
// func_name: 登録する関数名
// on_exec_user_func: 関数のハンドラ
NYS_API bool nys_reg_user_func(const char* func_name, nys_on_exec_user_func on_exec_user_func);

// define <symbol> 相当
// 現在のシンボル集合に加え、以後の nys_has_symbol() から見えるようにする。
// flushQueue() で DefSymbol として送出される。冪等。
NYS_API bool nys_define_symbol(const char* name);

// 指定のシンボルが現在のシンボル集合に定義されていれば true を返す
// (集合は Start コマンドが運ぶシンボルと nys_define_symbol() で足したもの)
NYS_API bool nys_has_symbol(const char* name);

// キューに登録した設定情報をリセットする。
NYS_API bool nys_reset_setting(void);

// nys_reset_settingを呼んだ後、*.mayuを読み込む処理を行う。
// これを使用する場合は、on_load_setting内で "return nys_load_mayu();" のように記述すること。
NYS_API bool nys_load_mayu(void);

// adhocなキーシーケンスの実行をEngine側に要求する
// - キーシーケンスでの &ExecUserFunc (@FuncName も同じ) は使用禁止 (無限ループ防止のため実装内でガード、falseを返す)
// - on_exec_user_func内で使用する (そのコールバックのトリガーコンテキストで実行される)
// - on_load_setting内では使用禁止 (falseを返す)
NYS_API bool nys_exec_keyseq(const char* actions);

// 指定パスの .mayu ファイルをコンパイルしてキューに積む
// path: UTF-8 ファイルパス (相対パスは設定ファイル探索パス (config → root) から解決)
// on_load_setting 内でのみ有効
NYS_API bool nys_include_mayu(const char* path);

// NYamy のディレクトリ構成 (UTF-8、末尾セパレータなし)
// nyamy が起動前に環境変数 NYAMY_ROOT / NYAMY_HOME / NYAMY_CONFIG に設定した値。
// nyamy を介さずに起動された場合は、実行ファイルのディレクトリと
// %LOCALAPPDATA%\NYamy から導出する
//   root   : nyamy.exe のあるディレクトリ (配布物の .mayu / .rb)
//   home   : ユーザーデータ。"<home>\Lib" は $LOAD_PATH に載る
//   config : ユーザー設定 (nyamy.ini, .mayu, .mayu.rb)
// 設定ファイルは config → root の順に探索される
// 返り値: プロセス寿命で有効。NULL にはならない。いつでも呼べる
NYS_API const char* nys_paths_root(void);
NYS_API const char* nys_paths_home(void);
NYS_API const char* nys_paths_config(void);

// 設定ファイル名を絶対パスに解決する (コンパイルなし)
// name: ファイル名 (NULL または "" でデフォルト .mayu を探索)
//       絶対パス: 読み取り可能かだけを確認
//       相対パス: 設定ファイル探索パス (config → root) から検索
// out_path: 解決した絶対パス (NULL 可) — 呼び出したコールバックから戻るまで有効
// 返り値: ファイルが見つかれば true (見つからない場合は nys_last_error() にエラーが入る)
// on_load_setting / on_exec_user_func 内で有効
NYS_API bool nys_resolve_config_path(const char*  name,
                                    const char** out_path);

// キー名またはスキャンコード文字列をスキャンコード WORD 値に解決する
// WORD は (prefix<<8)|code。prefix は 0x00(通常)/0xE0/0xE1 で、
// レジストリ Scancode Map と同じエンコード。
// str: 先行する nys_def_key で定義済みのキー名 (大文字小文字非区別、エイリアス可)、
//      またはスキャンコードリテラル ("0x1c", "E0-0x1c", "E1-0x0f", 十進 "28")。
//      キー名を優先し、未定義の場合はリテラルとして解釈する。
// 返り値: WORD 値 (0..0xE1FF)。解決不能なら -1
// on_load_setting 内でのみ有効 (キー名解決は nys_def_key 実行後に有効)
NYS_API int nys_sc_resolve(const char* str);

// キャッシュ済みレジストリ Scancode Map のエントリ数を返す
// マップは初回アクセス時に遅延読み込みされ、新しい設定ロードでクリアされる。
// Scancode Map 未設定 / 値が不正な場合は 0 を返す
NYS_API int nys_scancode_map_length(void);

// Scancode Map の 1 エントリを WORD 値で読み出す (エンコードは nys_sc_resolve 参照)
// from_word: 変換元スキャンコード, to_word: 変換先スキャンコード (0 はキー無効化)
// 両 out ポインタは NULL 可。idx が範囲外なら false を返す
NYS_API bool nys_scancode_map_entry(int idx, unsigned* from_word, unsigned* to_word);

// word (nys_sc_resolve で解決した値) が "def option nls-keys" で登録されていれば true を返す
// 直近の nys_def_option("nls-keys", ...) の内容を、Setting の構築と同じ方法で解釈したもの。
// その呼び出しより後に定義したキーは、オプションを設定し直すまで見えない
// on_load_setting 内でのみ有効
NYS_API bool nys_is_nls_key_word(int word);

// 最後のエラーメッセージを返す (UTF-8 NUL 終端)
// エラーなし / 未発生の場合は NULL を返す
NYS_API const char* nys_last_error(void);

// --- ログ出力 ---------------------------------------------------------------
// 出力先は stderr。1 回の呼び出しにつき 1 行で、レベルのタグが付く
// (nyamy 側がタグを見てフィルタし、タイムスタンプを付ける)
// 本文に改行が含まれる場合は行ごとに分割し、各行にタグを付ける

// ログの重大度 (値は nyamy 側の LogLevel と一致させてある)
typedef enum {
	NYS_LOG_ERROR = 0,
	NYS_LOG_WARN  = 1,
	NYS_LOG_INFO  = 2,
	NYS_LOG_DEBUG = 3,
} NYsLogLevel;

// 1 メッセージを出力する。レベルが閾値を通らない場合は何もしない
NYS_API void nys_log(NYsLogLevel level, const char* msg);

// 実効閾値 (2 つの閾値のうち厳しいほう) を返す
NYS_API NYsLogLevel nys_log_level(void);

// スクリプト側の閾値を設定する。nyamy 側より緩い値は出力には影響しないが、
// 値そのものは保持される
NYS_API void nys_set_log_level(NYsLogLevel level);

// このレベルのメッセージが出力されるか。重いメッセージの生成を省くために使う
NYS_API bool nys_would_log(NYsLogLevel level);
```

> **閾値を 2 つ持つ理由**
> nyamy が公開する閾値 (ログダイアログの「詳細」チェックボックス) と、スクリプトが `nys_set_log_level()` で設定する閾値を**別々に保持**し、出力判定は**両方を通ったときだけ**行う (＝厳しいほうが効く)。値は「大きいほど詳細」なので、実効閾値は `min(nyamy 側, スクリプト側)`。スクリプト側の初期値は `NYS_LOG_DEBUG` (最も緩い) で、未設定なら nyamy 側の値がそのまま効く。こうしておくと、スクリプトが debug を出しっぱなしにしていても**「詳細」チェックの ON/OFF で出す/止めるを切り替えられる**。どちらか一方を上書きで潰す方式では、この状態が失われる。
>
> 実効閾値は**キャッシュしない**。判定は int 2 個の比較 1 回で、`nys_log()` はメッセージ文字列を生成し終えた後に呼ばれるため誤差の範囲。更新点が 2 箇所 (`SetLogLevel` 受信 / `nys_set_log_level()`) あるので、キャッシュは再計算漏れのバグ源になるほうが問題になる。重い文字列生成の回避は `nys_would_log()` (Ruby では `log.debug?`) が担当する。
>
> 詳細レベルの伝達は ctrl ストリームの `SetLogLevel` (`0x03`、LogLevel 1 バイト) で行う。「詳細」チェックが切り替わったときに送られる ([protocol.md](protocol.md))。scripter のログの大半はロード時に出るが、ロードは Start 直後の一度きりなので、**「詳細」をチェックしただけでは読み込み時の debug は出てこない** (リロードが要る)。自動リロードも案内メッセージも出さない方針で、これはユーザー向けマニュアルに記載してある。

> **C++ 専用ヘルパー (`extern "C"` 外)**
> 上記 4 関数の `LogLevel` 版が `NYS_API` で export されている。`NYsLogLevel` ではなく nyamy と共通の `LogLevel` (`log_level.h`) を直接取るので、DLL 内部と単体テストはこちらを使う。
>
> | 関数 | 役割 |
> |---|---|
> | `nysLogUtf8(LogLevel, const char*)` | 1 メッセージを出力。改行は行ごとに分割してタグを付ける |
> | `nysEffectiveLogLevel()` | 実効閾値 (2 つのうち厳しいほう) |
> | `nysSetLogLevelFromNyamy(LogLevel)` | nyamy 側の閾値を記録する (Start / `SetLogLevel` の受信時) |
> | `nysSetLogLevelFromScript(LogLevel)` | スクリプト側の閾値を記録する |
> | `nysWouldLog(LogLevel)` | このレベルが出力されるか |

> **C++ 専用ヘルパー (`extern "C"` 外)**
> `parseScancodeMapBlob(const unsigned char* data, size_t len, std::vector<std::pair<uint16_t,uint16_t>>& out)`
> — レジストリ "Scancode Map" の生バイナリ blob を (変換元, 変換先) WORD ペア列に
> パースする。単体テストから直接呼べるよう `NYS_API` で export している。
> blob レイアウト: header1(4) + header2(4) + count(4) + count 個の DWORD エントリ
> (末尾は null 終端なのでマッピング数は count-1)。各 DWORD は HIWORD=変換元・
> LOWORD=変換先。不正な blob では false を返し out を空にする。

> **自動定義シンボル**
> scripter は Start コマンド受信時に Scancode Map を読み、`0x01` (Esc) /
> `0x1D` (LControl) が変換元または変換先に現れていればシンボル
> `SCM-REMAP-ESC` / `SCM-REMAP-LCTRL` を定義する (`defineScancodeMapSymbols()`)。
> `on_load_setting` より前に確定するので `nys_has_symbol()` からも `.mayu` の
> `if` からも参照できる。C API 自体の追加はない。
> テスト用に、`NYAMY_TEST_HOOKS` 付きビルドでのみ環境変数 `NYAMY_SCANCODE_MAP`
> (blob の 16 進表記) でレジストリ読み取りを差し替えられる。配布ビルドには
> この分岐は含まれない。

### 初期化処理とイベントループ

1. scripterプロセスが起動し、`nys_start(callbacks, exeCtx)` を呼ぶと、
   環境変数 `NYS_CTRL` / `NYS_CMD` からパイプハンドルを取得して初期化処理を行なった後、
   `callbacks->on_load_setting(exeCtx)` が呼ばれる。
2. `on_load_setting` が `true` を返すと、キューイングした設定情報および CmdCommit を送信。以後コマンド要求待ち。
    - `false` を返すとキューを破棄してログに出す。Engine へは何も送らないので、現在の設定がそのまま残る。
3. Engineがユーザー定義関数呼び出し (`&ExecUserFunc` / `@func_name`) を実行すると、ctrlチャネル経由でExecUserFuncコマンドと引数・トリガーコンテキストが届く。
    scripterは関数名で `nys_reg_user_func` に登録したハンドラをルックアップし、`(exeCtx, func_name, args)` として呼び出す。
    - ユーザー定義関数内で、Engineのキーシーケンスを実行したい場合は、`nys_exec_keyseq()` を呼び出す。
      トリガーコンテキストは内部で自動的に引き継がれる。
4. Engineが終了を選択すると、`callbacks->on_quit(exeCtx)` が呼ばれた後 `nys_start()` が終了する。
    - 設定の再読み込みも同じ経路で、Engine は scripter プロセスを終了させてから起動し直す。

`nys_start()` は 2 スレッドで動く。ctrl ストリームの読み出しは専用スレッドが行い、
コールバックは呼び出し元スレッドで実行される。したがって手順 1〜3 のコールバック実行中でも
Quit / EOF は即座に観測される。観測後もキュー済みのジョブは順に実行され、
`nys_set_quit_timeout()` で指定した時間内に終わらなければプロセスごと強制終了される
(詳細は [protocol.md の Quit](protocol.md#quit-0xff))。

ExecUserFunc の保留は 64 件が上限。ctrl パイプを常時 drain するようになった代わりに、
溢れた分はここで捨ててログに出す (以前はパイプが満杯になることで nyamy 側が捨てていた)。

### CmdCommit 後のメモリ管理

CmdCommit 送信後、以下の情報はプロセス終了時まで**恒久的に保持**される。

| 情報 | 理由 |
|------|------|
| **登録済み KeySeq**（`nys_reg_keyseq`）| インデックス値は Engine との間で共有される識別子であり、プロセスライフタイム中は安定している必要がある。名前→インデックスのマッピングを保持することで、重複登録を避けつつ同一インデックスを返せる。KeySeq の実データ（actions 文字列）は Engine が保持するため scripter 側では不要。 |
| **シンボル**（プロセス起動時に渡されたシンボルセット）| on_load_setting 呼び出し時に参照するため、少なくとも on_load_setting の実行期間中は保持が必要。プロセスライフタイム中に変化しないため、解放せず保持する方が実装上簡潔。 |
| **登録済みユーザー関数**（`nys_reg_user_func`）| CmdCommit 後も Engine から ExecUserFunc が随時届くため、関数名→ハンドラのマッピングを常に参照できる必要がある。 |

上記以外の設定情報構築に使用したメモリ（キーマップ定義、キー/モディファイア定義、中間コンパイル状態など）は CmdCommit 送信後に解放できる。これらは CmdStream 経由で Engine に転送済みであり、scripter 側では不要となる。
