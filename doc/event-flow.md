# Engine イベント処理フロー

Engine を中心としたキーボード/マウスイベントの処理フローと、設定再読み込みフローを示す。

---

## 1. キーボード/マウス入力フロー

```mermaid
---
config:
  layout: elk
---
flowchart TD
    A([ユーザー入力<br>キー押下 / マウスボタン])
    AS([scripter からの<br>ExecKeySeq])

    subgraph hook_dll["hook.cpp (DLL)"]
        B["lowLevelKeyboardProc()<br>WH_KEYBOARD_LL コールバック"]
        B2["lowLevelMouseProc()<br>WH_MOUSE_LL コールバック"]
    end

    subgraph engine_detour["engine.cpp — デトゥア (フックコールバック)"]
        C["Engine::keyboardDetour(KBDLLHOOKSTRUCT*)<br>injected イベントをスキップ<br>KEYBOARD_INPUT_DATA を生成"]
        C2["Engine::mouseDetour(WPARAM, MSLLHOOKSTRUCT*)<br>マウスイベントを擬似 MakeCode(1〜9) に変換<br>E1 フラグでキーボードと区別"]
    end

    subgraph scripter_path["scripter → engine (ExecKeySeq パス)"]
        SC["CmdProcessor::operator()(CmdArgsExecKeySeq)<br>AdHocMaterializer::materialize()"]
        SS["Engine::scheduleAdHocKeySeq()<br>AdHocKeySeq をキューに投入"]
    end

    subgraph queue["engine.cpp — 入力キュー"]
        D[/"m_inputQueue (deque&lt;InputEvent&gt;)<br>variant&lt;KEYBOARD_INPUT_DATA, AdHocKeySeq,<br>shared_ptr&lt;Setting&gt;&gt;<br>m_queueMutex で保護<br>SetEvent(m_readEvent)"/]
    end

    subgraph handler["engine.cpp — Engine::keyboardHandler()<br>専用スレッド (keyboardHandlerThread)"]
        E["キューから InputEvent をデキュー"]
        F["checkFocusWindow()<br>フォーカスウィンドウ確認・キーマップ更新"]
        G{設定有効?<br>m_setting / m_isEnabled}
        GV{AdHocKeySeq?}
        H["キー検索<br>m_currentKeymap->searchKey()<br>修飾キー状態取得: getCurrentModifiers()"]
        I["fixModifierKey()<br>AssignMode 決定<br>normal / true / oneShot / oneShotRepeatable"]
        IA["reconstructCurrentFromContext()<br>Current.m_adhocKeySeq をセット<br>Type_Down をセット"]
        J["beginGeneratingKeyboardEvents()<br>イベント生成エントリ<br>(再帰ガードリセット / prefix 処理 / before_key_down)"]
    end

    subgraph generate["engine.cpp — イベント生成チェーン"]
        K["generateKeyboardEvents()<br>m_adhocKeySeq あり → Part_all で直接実行<br>なし → キーマップ検索<br>m_isAborting なら打ち切り"]
        L["generateEvents()"]
        M["generateActionEvents()"]
        N["generateKeySeqEvents()"]
        O["generateKeyEvent()"]
        SY["funcSync() / funcWait()<br>waitWhileUnlocked() で駐機<br>m_mutex を解放して待つ<br>完了 / タイムアウトで続行、<br>シャットダウンで打ち切り"]
    end

    P["injectInput()<br>OsInput (Win32Input) の SendInput() で<br>Windows へ再注入"]
    Q([Windows が通常キー入力として処理])

    A -->|WH_KEYBOARD_LL| B
    A -->|WH_MOUSE_LL| B2
    AS -->|cmd パイプ| SC --> SS
    B -->|g.m_keyboardDetour コールバック| C
    B2 -->|g.m_mouseDetour コールバック| C2
    C --> D
    C2 --> D
    SS --> D
    D -->|m_readEvent シグナル| E
    E --> F
    F --> G
    G -->|無効 / 無効化中| P
    G -->|有効| GV
    GV -->|AdHocKeySeq| IA --> J
    GV -->|KEYBOARD_INPUT_DATA| H
    H -->|キーマップにヒット| I
    H -->|ヒットなし| P
    I --> J
    J --> K --> L --> M --> N --> O --> P
    M -.->|"&amp;Sync / &amp;Wait は<br>ここから駐機に入る"| SY
    P --> Q
```

### 擬似マウス MakeCode 対応表

| MakeCode | 意味 |
|----------|------|
| 1 | 左クリック |
| 2 | 右クリック |
| 3 | 中クリック |
| 4 | ホイール上 |
| 5 | ホイール下 |
| 6 | XButton1 |
| 7 | XButton2 |
| 8 | 水平ホイール左 |
| 9 | 水平ホイール右 |

### ExecKeySeq と通常キーの処理比較

| 処理 | 通常キー | ExecKeySeq |
|------|----------|-----------|
| キューの型 | `KEYBOARD_INPUT_DATA` | `AdHocKeySeq` |
| キーマップ検索 | `searchKey()` で実施 | `m_adhocKeySeq` オーバーライドでスキップ |
| 再帰ガードリセット | `beginGeneratingKeyboardEvents` で実施 | 同上 (共有) |
| `before_key_down` 発火 | `beginGeneratingKeyboardEvents` で実施 | 同上 (共有) |
| prefix キー状態管理 | `beginGeneratingKeyboardEvents` で実施 | 同上 (共有) |
| `m_emacsEditKillLine` リセット | `beginGeneratingKeyboardEvents` で実施 | 同上 (共有) |
| キーマップ base リセット | `beginGeneratingKeyboardEvents` で実施 | 同上 (共有) |
| modifier / oneShot 処理 | `keyboardHandler` 通常パスで実施 | 非適用 |
| `generateKeySeqEvents` の Part | Down / Up (物理押下に応じて) | `Part_all` |

### 入力キューの排他

入力キュー `m_inputQueue` に積むのは、キーボード / マウスのフック、UI スレッドの `scheduleSetting()`、scripter data スレッドの `scheduleAdHocKeySeq()` で、取り出すのは engine スレッドだけである。排他は `m_queueMutex`、起床は手動リセットのイベント `m_readEvent` で行い、次の 3 つを常に成り立たせる。

- キューへの操作は、積む側も取り出す側も、すべて `m_queueMutex` の中で行う
- 誰も `m_queueMutex` を持っていない間は、キューが空でなければ `m_readEvent` がシグナル状態にある。積む側は push と `SetEvent()` をロックの中で行い、engine スレッドはロックの中でキューが空のときだけ `ResetEvent()` する。`unlocked()` はロックの外で `SetEvent()` するだけなので、余分に起こすことしかない (起きてキューが空なら待ちに戻る)
- `m_queueMutex` を持ったまま他のロックを取らない。積む側は `m_mutex` にもログにも触れず、engine スレッドは注入や `m_mutex` を伴う処理 (再同期を含む) の前に手放す。フックスレッドがここで待たされると、そのキーはタイムアウトで NYamy を素通りする

engine スレッドは `SignalObjectAndWait(m_queueMutex, m_readEvent, ...)` で待つが、**この API は待ち終わってもミューテックスを取り直さない**。そのため戻った直後に取り直す。手放してから待ちに入るまでの間に `SetEvent()` が入っても、イベントは手動リセットなので消えずに残り、待ちはすぐ戻る。また、この API が手放すのは 1 段だけなので、どの経路でも入る直前に持っているのはちょうど 1 段にしておく。2 段持ったまま入ると待っている間もロックが残り、フックが止まる。

旧 Yamy 以来この取り直しが無く、engine スレッドはキューをロック無しで触っていた (#18)。キーイベントが 2 つほぼ同時に届くと、後の方が次の打鍵まで処理されない、失われる、2 回読まれる、といったことが起き、修飾キーの解放でこれが起きると押しっぱなしになる。

キュー・ミューテックス・イベントは、`Engine::start()` でフックを導入するより先に作る。フックは導入した瞬間からキーを積みにくるためである。

---

## 2. フォーカス追跡フロー

WH_GETMESSAGE / WH_CALLWNDPROC フックは **グローバルフック** (threadId=0) であり、
フックを登録したプロセスのビット数に対応した DLL がフック対象プロセスに注入される。

- **nyamy.exe (64-bit)** が `installMessageHook()` を呼ぶ → **nyamy64.dll** が 64-bit プロセスに注入
- **nyamyd32.exe (32-bit)** が `installMessageHook(0)` を呼ぶ → **nyamy32.dll** が 32-bit プロセスに注入

どちらの DLL も同じ hook.cpp を共有しており、フォーカス変化を **メールスロット** で nyamy.exe へ送る。

### フォーカス・スレッド・メッセージキューの関係

以降の仕組みは、この 3 つの関係を押さえていないと「なぜスレッドを追いかけるのか」が読み取れない。**先にここを読むこと。**

#### Win32 側の前提

- キーボードフォーカスは**プロセス単位でもウィンドウ単位でもなく、メッセージキュー単位**で 1 つ。既定ではスレッドごとに 1 本のキューを持つので、実質「スレッドごとに 1 つ」になる
- したがって **`GetFocus()` は呼び出したスレッドのキューのフォーカスウィンドウしか返さない。** 他スレッドのフォーカスは見えない
- 複数スレッドのキューは結合されうる (API としては `AttachThreadInput()`)。結合されると、その**グループ全体で 1 つのフォーカス**を共有する。WinUI 3 のアプリは**結合された状態にあることを実測で確認済み**で、トップレベルと入力コントロールが別スレッドでありながら 1 つのフォーカスを持つ。どの API で結合されているかまでは追っていない (後述の「マルチ UI スレッドのアプリ」)
- 外から覗く手段は `GetGUIThreadInfo()`。スレッド ID を渡すとそのスレッド (結合されていればそのグループ) の `hwndFocus` / `hwndActive` が得られる

#### 追跡が何に使われるか

**キーの出力先を決めるためではない。** 用途は 3 つある。

| 用途 | 使うもの | 実体 |
|---|---|---|
| **入力の分類** | フォーカスウィンドウの**クラス名とタイトル** | どの `window` キーマップを当てるかの照合。追跡の主目的で、大半はこれ |
| **ウィンドウ操作の宛先** | フォーカスウィンドウの **HWND** | `&WindowMaximize` / `&WindowMove` / `&WindowRaise` / `&WindowIdentify` など。`m_hwndFocus` が `FunctionParam::m_hwnd` になる (engine.cpp) |
| **対象スレッド上での実行** | 対象の **HWND とスレッド** | `&SetImeString` / `&SetImeStatus` / `&Recenter` / `&Sync`。後述 |

#### 出力側は宛先を持たない

**リマップ結果の注入は `SendInput()` で、宛先を指定できない。** システム全体の入力キューへ入り、その瞬間フォーカスを持っているところへ届く (`injectInput()`, engine.cpp)。nyamy は届け先を選んでいないし、選べない。

この非対称性が全体の形を決めている。**入る側 (分類) はスレッドを知る必要があり、出る側 (注入) は知りようがない。** 生成中のキーシーケンスの途中でフォーカスが移れば、残りは移った先へ入る。`&Sync` / `&Wait` はその順序を取るための道具であって、宛先を固定する手段ではない。

#### threadId は「突き合わせの鍵」

報告側と照会側は別々の経路でスレッドに辿り着き、**スレッド ID で出会う**。

```mermaid
---
config:
  layout: elk
---
flowchart LR
    subgraph app["対象アプリのプロセス"]
        T1["UI スレッド A<br>トップレベル窓"]
        T2["UI スレッド B<br>入力コントロール"]
        DLL["nyamy64.dll / nyamy32.dll<br>notifySetFocus()"]
    end
    subgraph ny["nyamy.exe"]
        FOT[("m_focusOfThreads<br>threadId → hwnd / class / title")]
        CFW["checkFocusWindow()"]
        KM["キーマップ選択"]
    end

    T1 -.->|"GetFocus() は自スレッドのキューのみ"| DLL
    T2 -.->|"GetFocus() は自スレッドのキューのみ"| DLL
    DLL -->|"threadId 付きで通知<br>(メールスロット)"| FOT
    CFW -->|"GetForegroundWindow()<br>→ GetGUIThreadInfo()<br>→ hwndFocus の所有スレッド"| FOT
    FOT --> KM
```

- **報告側** (`notifySetFocus()`, hook.cpp): 対象プロセスに注入された DLL が、フォーカス変化のメッセージを見て `GetFocus()` を呼ぶ。取れるのは自スレッドのフォーカスだけなので、報告は必然的に「スレッド X のフォーカスは窓 H、クラスは C」という形になる
- **保管** (`setFocus()`, engine.cpp): nyamy は **threadId をキー**に `m_focusOfThreads` へ積む
- **照会側** (`checkFocusWindow()` → `focusThreadOf()`, engine.cpp): キーイベントごとに `GetForegroundWindow()` から始め、`GetGUIThreadInfo()` で `hwndFocus` を得て、**その所有スレッド**の ID で引く

つまり threadId は**送信先ではなく結合キー**。両側がスレッドでしか物を言えないため、そこで突き合わせている。この鍵が外れると「登録はあるのに引けない」「別スレッドのエントリを引く」という形で壊れ、症状はウィンドウ別キーマップが効かないことになる。後述の「マルチ UI スレッドのアプリ」はまさにこの鍵が外れていた話。

#### なぜ nyamy 自身で調べないのか

照会側は毎回 `GetForegroundWindow()` を引いているのだから、クラス名も自分で取れそうに見える。実際、コンソールウィンドウについては `checkFocusWindow()` が自前で `GetClassName()` / `GetWindowText()` を引く経路を持っている。それでも通知に頼るのは、**アプリの中でしか分からない状態があるため**。

- **メニューループ中は `MENU` として報告される** (`t.m_isInMenu` → `getClassNameTitleName()`, hook.cpp)。メニューに入った/出たは `WM_ENTERMENULOOP` / `WM_EXITMENULOOP` を見ないと分からず、外からは取れない
- タイトルの制御文字のエスケープなど、照合対象の正規化が DLL 側で行われている (自前で引くコンソール経路も同じエスケープを再現している)
- 後述のスレッド固有処理のために、いずれにせよ DLL は対象プロセスに要る

#### 対象スレッド上でしか実行できない処理

IME 操作はスレッド固有のコンテキストを触るので、**nyamy のプロセスからは実行できない**。`&SetImeString` の流れ (`funcSetImeString()`, function.cpp):

1. nyamy が `PostMessage(m_hwndFocus, WM_MAYU_MESSAGE, MayuMessage_funcSetImeString, 長さ)` — **対象スレッドのメッセージキューへ**投げる
2. nyamy が名前付きパイプ (`m_hookPipe`) へ本文を書く
3. 対象プロセスの DLL が、そのスレッドの `getMessageProc()` でメッセージを拾い、パイプから読んで IME を操作する

`&Recenter` / `&SetImeStatus` も同じ経路。`&Sync` も同型で、nyamy が同期用スキャンコードを注入し、**それが対象スレッドのキューを通過したのを DLL が見て** `Notify::Type_sync` を返す (hook.cpp の `getMessageProc()`)。「対象アプリが注入済みの入力を実際に取り込み終えた」ことを知るための、スレッド単位のランデブーである (5 章)。

ここだけは HWND とスレッドが**本当の宛先**として働く。

### 通知チャネル

`notify()` (hook.cpp) が全通知の送出口で、経路は 2 つある。

| 経路 | 使用条件 | 性質 |
|---|---|---|
| メールスロット `NOTIFY_MAILSLOT_NAME` | 主経路。DLL 初期化時に `CreateFile` で開けた場合 | 非同期・ブロックしない |
| `WM_COPYDATA` + `SendMessageTimeout` | メールスロットを開けなかった場合のフォールバック | **同期**。相手が応答するまで送信元が止まる |

送信元は任意アプリのメッセージフック内 (`getMessageProc()`) なので、ここでブロックすると
**対象アプリのメッセージループが止まる**。これが経路選択を縛る最優先の制約で、
フォールバックが同期であることは既知の弱点である。

`Notify::Type` は 10 種 (setFocus / name / lockState / sync / threadAttach / threadDetach /
command32 / command64 / show / log) あり、すべて同じ経路を通る。

受信側は **専用スレッド** (`notifyReader()`, mayu.cpp) がメールスロットを
ブロッキング `ReadFile` で読み、`notifyHandler()` へ渡す。UI スレッドの
完了ルーチン (APC) ではない — APC はそのスレッドがアラータブル待ちに戻っている間しか
配送されず、タスクトレイメニューやモーダルダイアログの表示中は通知が滞留するため
(詳細は「5. `&Sync` / `&Wait` の同期待ち」)。したがって `notifyHandler()` は
受信スレッドと、フォールバック経由で UI スレッドから、同時に呼ばれうる。

```mermaid
---
config:
  layout: elk
---
flowchart TD
    subgraph proc_nyamy["nyamy.exe (64-bit)"]
        INIT["mayu.cpp<br>installMessageHook(m_hwndTaskTray)<br>→ nyamy64.dll を 64-bit プロセスへ注入"]
        SPAWN["mayu.cpp<br>CreateMutex(MUTEX_YAMYD_BLOCKER)<br>CreateProcess(nyamyd32.exe)"]
    end

    subgraph proc_nyamyd["nyamyd32.exe (32-bit)"]
        NYAMYD["yamyd.cpp:wWinMain()<br>OpenMutex(MUTEX_YAMYD_BLOCKER)<br>installMessageHook(0)<br>→ nyamy32.dll を 32-bit プロセスへ注入<br>WaitForSingleObject (mutex が解放されるまで待機)"]
    end

    subgraph hook_dll64["nyamy64.dll — hook.cpp (64-bit プロセス内)"]
        A64["getMessageProc()<br>WH_GETMESSAGE — フォーカス変化検出<br>ロックキー / IME 状態 / sync キーも検出"]
        A264["callWndProc()<br>WH_CALLWNDPROC — ウィンドウアクティブ化検出"]
        B64["notifySetFocus() / notifyLockState()<br>notifySync()<br>→ notify()"]
    end

    subgraph hook_dll32["nyamy32.dll — hook.cpp (32-bit プロセス内)"]
        A32["getMessageProc()<br>(同上・32-bit プロセス内で動作)"]
        A232["callWndProc()"]
        B32["notifySetFocus() / notifyLockState()<br>notifySync()<br>→ notify()"]
    end

    subgraph mayu_recv["mayu.cpp — 通知受信"]
        RD["notifyReader()<br>専用スレッド・ブロッキング ReadFile"]
        WCD["WM_COPYDATA ハンドラ<br>(フォールバック経路・UI スレッド)"]
        NH["notifyHandler()<br>両スレッドから同時に呼ばれうる"]
        NH_SF["case Type_setFocus<br>Engine::setFocus()"]
        NH_LS["case Type_lockState<br>修飾キー状態を更新"]
        NH_SY["case Type_sync<br>Engine::syncNotify()"]
    end

    subgraph engine_focus["engine.cpp — Engine"]
        C["Engine::setFocus()<br>FocusOfThreads マップを更新<br>スレッドID → FocusOfThread"]
        D["settings->m_keymaps.searchWindow()<br>クラス名正規表現 × タイトル正規表現<br>適用キーマップリストを決定"]
        E[/"m_currentFocusOfThread<br>m_currentKeymap を更新"/]
    end

    SPAWN -->|"起動"| proc_nyamyd
    INIT --> hook_dll64
    NYAMYD --> hook_dll32

    A64 --> B64
    A264 --> B64
    A32 --> B32
    A232 --> B32

    B64 -->|"メールスロット (主経路)"| RD
    B32 -->|"メールスロット (主経路)"| RD
    B64 -.->|"WM_COPYDATA (開けなかった場合)"| WCD
    B32 -.->|"WM_COPYDATA (開けなかった場合)"| WCD

    RD --> NH
    WCD --> NH
    NH --> NH_SF
    NH --> NH_LS
    NH --> NH_SY
    NH_SF --> C --> D --> E
```

### マルチ UI スレッドのアプリ

WinUI 3 のアプリは、**トップレベルウィンドウと入力コントロールが別スレッド**にある。Win11 のメモ帳では `Notepad` と `NotepadTextBox` / `RichEditD2DPT` が別スレッドで、タブごとにも分かれる。`Microsoft.UI.Content.DesktopChildSiteBridge` / `InputSiteWindowClass` が並ぶ典型的な WinUI 3 構成なので、**メモ帳固有ではなく WinUI 3 全般**に当てはまる。

この構造が、フォーカス追跡の前提を 2 つ壊していた (2026-08-15 に修正)。いずれも「フォーカス・スレッド・メッセージキューの関係」で述べた**突き合わせの鍵が外れる**話である。

1. **通知の潰し合い。** `notifySetFocus()` の重複判定に使う `m_hwndFocus` が `static Globals` にあり、プロセスグローバルだった。入力キューが結合された複数の UI スレッドが互いを潰し合い、後から名乗るスレッドの通知が抑止される。→ `m_hwndFocus` と `m_isInMenu` を `thread_local` へ移した
2. **引き方のずれ。** `checkFocusWindow()` は `GetForegroundWindow()` のスレッド＝**トップレベルのスレッド**で `m_focusOfThreads` を引くが、登録側はフックが `GetCurrentThreadId()` ＝**通知を出したフォーカス側のスレッド**で登録する。→ `focusThreadOf()` を追加し、**常にフォーカスウィンドウを辿ってその所有スレッドで引く**ようにした

2 は 1 を直しただけでは残る。フォーカスがスレッドをまたぐと新しい側だけが名乗るため、**フォアグラウンドのスレッドのエントリが陳腐化する**からで、`find` は成功してしまうのでフォールバックでは発動しない (メモ帳のタブを切り替えると前のタブのキーマップに張り付いていた)。

前提として**入力キューは結合している**ことを確認済み。メモ帳を前面にして `GetGUIThreadInfo(0, ...)` を引くと `hwndActive` はトップレベル、`hwndFocus` は別スレッド所有の `RichEditD2DPT` が返り、PID は同一。なお `GetGUIThreadInfo(tid, ...)` は対象が前面でないと `hwndActive` / `hwndFocus` とも 0 になるので、**この確認は必ず前面にしてから行うこと**。

`notifySetFocus()` は `GetFocus()` が NULL のときは通知しない (NYamy 側が必ず捨てるため)。`t.m_hwndFocus` の更新は続けるので、直後に届く実 hwnd は変化として検出される。

### ウィンドウ調査のターゲット選択

調査のクロスヘアは、カーソル下のトップレベルから子ウィンドウへ降りて対象を選ぶ。対象は `MayuMessage_notifyName` を PostMessage して名乗らせるので、**フック DLL が入っているプロセスのウィンドウでなければ意味がない**。そこで降下先を、トップレベルと同一プロセスが所有するもの、または**フック DLL (`nyamy64.dll` / `nyamy32.dll`) を持つプロセスが所有するもの**に限定している (`canDescendInto()` / `hasHookDll()`, `target.cpp`)。判定は Toolhelp のモジュール列挙で、スナップショットが取れないプロセス (サンドボックス・昇格) は「入っていない」扱い。1 件だけキャッシュし、ドラッグ開始で捨てる。

他プロセス所有の子ウィンドウには、降りるべきものと降りてはいけないものの両方がある。

- **降りるべき例**: WebView2 ホスト (Microsoft 365 Copilot など) は、ホストウィンドウの子として `msedgewebview2.exe` 所有の `Chrome_WidgetWin_1` をぶら下げる。ここには DLL が入っており、**フォーカスを取るのもこのウィンドウ**なので、`window` の照合対象も `&WindowIdentify` の出力もこれになる。かつて降下をプロセス境界で打ち切っていたため、調査だけがホスト側の外側ウィンドウ (`M365Copilot.exe:...:Chrome_WidgetWin_0`) を報告し、**両者が食い違っていた**。
- **降りてはいけない例**: Chromium 系アプリ (Edge、VSCode/Electron、WebView2) は、**サンドボックス化された GPU プロセスが所有する `Intermediate D3D Window`** もトップレベルの子としてぶら下げる。サンドボックスにより DLL を注入できないので、そこへ `MayuMessage_notifyName` を送っても誰も応答せず、**エラーも出ないままログが無反応**になる。子ウィンドウの降下は矩形の包含で判定するが、VSCode ではこのウィンドウと `Chrome_RenderWidgetHostHWND` の矩形が完全に一致するため、等号込みの判定では**後に列挙された GPU プロセス側が後勝ち**する。Edge で「カーソルを上下に動かすと挙動が変わる」のはこれが理由で、`Chrome_RenderWidgetHostHWND` がページ領域しか覆っていないため、その外では GPU ウィンドウが選ばれていた。

なお調査は**カーソル下**、`&WindowIdentify` は**フォーカス**を報告するので、両者の一致は原理的に保証されない (Edge のタブバーにカーソルを置けば当然違うものが出る)。上記は「同じウィンドウを指しているのに違う結果になる」ケースの話。

### nyamyd32 のライフサイクル

| フェーズ | 処理 |
|--------|------|
| 起動 | `OpenMutex(MUTEX_YAMYD_BLOCKER)` が成功した場合のみ動作 (nyamy.exe が保持) |
| 動作中 | `installMessageHook(0)` → nyamy32.dll を 32-bit プロセスへグローバル注入 |
| 終了 | nyamy.exe が `ReleaseMutex()` → `WaitForSingleObject` が解除 → `uninstallMessageHook()` して終了 |

---

## 3. 設定再読み込みフロー

設定リロード時は scripter プロセスを再起動する。
`ScripterManager::start()` は `std::async` で `launchScripter()` を起動し、即座に返る。
初回起動時も同じ `start()` を呼ぶ（mayu.cpp）。

```mermaid
---
config:
  layout: elk
---
sequenceDiagram
    participant mayu as mayu.cpp<br/>(メインスレッド)
    participant sm as scripter_manager.cpp<br/>ScripterManager
    participant async as scripter_manager.cpp<br/>launchScripter() [async]
    participant dt as scripter_manager.cpp<br/>dataThread / runReader()
    participant sc as nyamy_scripter.cpp<br/>scripter_engine()
    participant eng as engine.cpp<br/>keyboardHandler() [engine スレッド]

    mayu->>sm: start(configName, configPath, syms)
    sm->>async: std::async → launchScripter()

    Note over async: 既存 scripter が起動中なら
    async->>sc: sendQuit() → CtrlId::Quit + ctrl パイプ close
    sc->>sc: ctrl スレッドが Quit/EOF 受信 → Job{Quit} を積む<br/>script スレッドが実行中でも観測される
    async->>async: forceStop(5000)<br/>(reader を停止イベントで畳み、<br/>process を待ち、残れば TerminateProcess)
    async->>async: closeHandles() / m_quitSent=false

    async->>sc: CreateProcess(nyamy-scripter.exe)<br/>パイプ確立 + dataThread / msgThread 起動
    async->>sc: CtrlStreamWriter::writeStart(syms)<br/>→ ctrl パイプ書き込み

    sc->>sc: ctrlReader.readNext(id)<br/>CtrlId::Start を受信 → Job{Start} を積む
    sc->>sc: ctrlReader.readStart()
    sc->>sc: script スレッドが Job{Start} を実行<br/>on_load_setting() コールバック → mruby が DSL を評価<br/>(key/keymap 定義がキューに溜まる)
    sc->>sc: flushQueue()<br/>キューを CmdStreamWriter へ書き出し<br/>Include は MayuParser + MayuCompiler で展開
    sc->>dt: CmdStreamWriter::writeCommit()<br/>→ cmd パイプへ CmdId::Commit(0xFF) 書き込み

    dt->>dt: CmdProcessor::process()<br/>m_builder 初期化 (Global キーマップ設定)<br/>各コマンドを std::visit で SettingBuilder に積む
    dt->>dt: CmdId::Commit 受信<br/>SettingBuilder::build() → Setting<br/>m_builder.reset() → ビルダー解放<br/>onCommit コールバック実行
    dt->>dt: ScripterManager::setPendingSetting()<br/>static な単一スロットへ Setting の shared_ptr を move<br/>(旧 Setting が残っていればここで解放)
    dt->>mayu: PostMessage(WM_ScripterSettingReady, 0, 0)<br/>ペイロードなし。通知が失われても<br/>スロット上書き/終了時クリアで解放される

    mayu->>mayu: WM_APP_scripterSettingReady ハンドラ<br/>ScripterManager::takePendingSetting()<br/>スロットが空なら何もしない
    mayu->>eng: Engine::scheduleSetting()<br/>入力キューへ push_back<br/>(UI スレッドはここで解放される)
    eng->>eng: keyboardHandler() でイベント境界に取り出し<br/>Engine::applySetting()
```

UI スレッドで直接 `m_setting` を差し替えず、engine スレッドの入力キュー
(`InputEvent` variant) に載せてイベント境界で適用する。これにより

- キューに溜まった旧設定下のキーイベントより後に切り替わる
- `&Sync` / `&Wait` の同期中を待つ必要がなくなる (取り出し地点では
  `m_isSynchronizing` が必ず false)。適用中に Setting が差し替わらないため、
  キーシーケンスが保持している `Key*` / `Keymap*` が宙に浮かない
- UI スレッドがメッセージループへ即座に戻る

### Engine::applySetting() の内部処理 (engine.cpp)

```mermaid
---
config:
  layout: elk
---
flowchart TD
    A["Engine::applySetting(shared_ptr&lt;Setting&gt;)"]
    B["旧設定のキー押下状態を保存<br>m_key->m_isPressed など"]
    C["m_setting をアトミック更新<br>memory_order_release"]
    D["g_hookData->m_correctKanaLockHandling を更新"]
    E["全 FocusOfThread のキーマップを再検索<br>settings->m_keymaps.searchWindow()"]
    F{"globalFocus に<br>マッチするキーマップは<br>あるか"}
    G["m_currentFocusOfThread を globalFocus にリセット<br>m_currentKeymap を globalFocus.front() に設定"]
    H["内部エラーを出力<br>m_currentFocusOfThread / m_currentKeymap を NULL に"]
    I["反映ログを出力<br>setting activated: N keymaps, ..."]
    J([完了])

    A --> B --> C --> D --> E --> F
    F -- あり --> G --> I --> J
    F -- なし --> H --> I --> J
```

E は**無条件**で全件を回す。`m_currentFocusOfThread` が非 NULL のときだけ回していた時期があり、その状態は engine スレッドが最初のイベントを取り出すまで NULL のままなので、**初回ロードで再検索が丸ごと飛ぶことがあった**。Setting が無い間に来たフォーカス通知は `setFocus()` がキーマップ空のまま登録し、`setFocus()` はウィンドウが変わらない限り再訪しないため、そのスレッドは以後キーマップを持たないままになる。`checkFocusWindow()` がそれを拾うと `m_currentKeymap` が NULL になり、キーは素通し、打鍵ごとに内部エラーが出る。

F の分岐は防御的なもの。Global キーマップは `Type_windowOr` × 空正規表現で必ずマッチするので、ローダーが作る Setting でここが「なし」になることはない。空リストへの `front()` が未定義動作で、しかも返る値が NULL ではないため `keyboardHandler()` のガードを素通りしてしまうので、`checkFocusWindow()` の `NO GLOBAL FOCUS` 分岐と同じ状態へ落としてある。

---

## 4. スレッド構成

```mermaid
---
config:
  layout: elk
---
flowchart LR
    subgraph proc_nyamy["nyamy.exe プロセス (64-bit)"]
        T_main["メインスレッド<br>mayu.cpp<br>Win32 メッセージループ"]
        T_notify["通知受信スレッド<br>mayu.cpp<br>メールスロットをブロッキング ReadFile<br>→ notifyHandler()"]
        T_kb["InputHandler (キーボード)<br>engine.cpp<br>WH_KEYBOARD_LL フックを保持"]
        T_mouse["InputHandler (マウス)<br>engine.cpp<br>WH_MOUSE_LL フックを保持"]
        T_handler["keyboardHandler スレッド<br>engine.cpp<br>キュー消費・キーマップ変換・イベント生成"]
        T_data["dataThread<br>scripter_manager.cpp<br>CmdStream 読み取り・Setting 構築"]
        T_msg["msgThread<br>scripter_manager.cpp<br>scripter ログ (UTF-16) 表示"]
    end

    subgraph proc_nyamyd["nyamyd32.exe プロセス (32-bit)"]
        T_nyamyd["wWinMain()<br>yamyd.cpp<br>nyamy32.dll を 32-bit プロセスへ注入<br>MUTEX_YAMYD_BLOCKER を監視"]
    end

    subgraph proc_sc["nyamy-scripter.exe プロセス"]
        T_scctrl["ctrl スレッド<br>nyamy_scripter.cpp<br>CtrlStream 読み出し専用・ジョブ投入<br>Quit 後のウォッチドッグ (自決)"]
        T_sc["script スレッド (main)<br>nyamy_scripter.cpp<br>ジョブ実行・mruby 評価・CmdStream 送出"]
    end

    App32[("32-bit アプリ<br>(nyamy32.dll 注入済)")]
    App64[("64-bit アプリ<br>(nyamy64.dll 注入済)")]
    Windows[(Windows)]

    T_kb -->|"WH_KEYBOARD_LL<br>→ keyboardDetour()"| T_handler
    T_mouse -->|"WH_MOUSE_LL<br>→ mouseDetour()"| T_handler
    T_handler -->|"SendInput()"| Windows
    T_data -->|"PostMessage(WM_APP_scripterSettingReady)<br>→ scheduleSetting() で入力キューへ"| T_main
    T_sc -->|"cmd パイプ (CmdStream)"| T_data
    T_sc -->|"msg パイプ (stdout+stderr)"| T_msg
    T_main -->|"ctrl パイプ (CtrlStream: Start / Quit)"| T_scctrl
    T_scctrl -->|"ジョブキュー (Start / ExecUserFunc / Quit)"| T_sc
    T_main -->|"CreateMutex + CreateProcess"| T_nyamyd
    T_nyamyd -->|"WH_GETMESSAGE / WH_CALLWNDPROC<br>DLL 注入"| App32
    T_main -->|"WH_GETMESSAGE / WH_CALLWNDPROC<br>DLL 注入"| App64
    App32 -->|"メールスロット (フォーカス / ロックキー / sync 通知)<br>notify()"| T_notify
    App64 -->|"メールスロット (フォーカス / ロックキー / sync 通知)<br>notify()"| T_notify
    App32 -.->|"WM_COPYDATA (フォールバック)"| T_main
    App64 -.->|"WM_COPYDATA (フォールバック)"| T_main
    T_notify -->|"setFocus() / setLockState() / syncNotify()"| T_handler
    T_sc -->|"scheduleAdHocKeySeq()<br>(ExecKeySeq / ExecUserFunc 結果)"| T_handler
```

通知受信スレッドから `T_handler` への矢印は、engine の状態を `m_mutex` 越しに更新する
という意味であり、スレッド間の起床ではない。`syncNotify()` だけは例外で、
`&Sync` で駐機している engine スレッドを `m_eSync` で起こす (「5. `&Sync` / `&Wait`
の同期待ち」参照)。

### スレッドごとの停止手段

| スレッド | 停止のさせ方 | 備考 |
|---|---|---|
| 通知受信 | `CancelIoEx()` で `ReadFile` を解除 | 確認できなければハンドルを閉じずスレッドも残す |
| InputHandler × 2 | `postQuit()` (WM_QUIT) | フックを保持しているため最優先で止める |
| keyboardHandler | `m_isStopping` + `SetEvent(m_readEvent)`<br>駐機中なら `m_eShutdown` | 2 経路あるのは `&Sync` / `&Wait` で駐機しうるため |
| dataThread / msgThread | `stopReaders()` (停止イベント) | overlapped 読み取りなので、scripter が生きていても止まる |

---

## 5. `&Sync` / `&Wait` の同期待ち

`&Sync` は「対象アプリが、いま送ったキーをメッセージループで受け取るまで待つ」機能である。
engine スレッドがキーシーケンスの途中で止まり、3 スレッド・2 プロセスをまたいだ通知が
返ってくるのを待つ。nyamy で最も同期の絡む箇所であり、扱いを誤ると
全キー入力が数秒止まる。

```mermaid
sequenceDiagram
    participant eng as engine スレッド
    participant app as 対象アプリのスレッド<br/>(nyamy64.dll 注入済)
    participant rd as nyamy 通知受信スレッド

    Note over eng: keyboardHandler() が m_mutex を保持
    eng->>eng: funcSync()<br/>ResetEvent(m_eSync) — 前回の残留シグナルを捨てる
    eng->>eng: g_hookData->m_syncKey = sync キーのスキャンコード
    eng->>app: generateKeyEvent(sync) → injectInput()
    eng->>eng: waitWhileUnlocked(m_eSync, 5000)<br/>ScopedUnlock で m_mutex を解放して待つ
    app->>app: getMessageProc() が m_syncKey と一致を検出
    app->>rd: notifySync() → メールスロット
    rd->>eng: Engine::syncNotify() → SetEvent(m_eSync)
    eng->>eng: m_mutex を再取得<br/>m_syncKey = 0 に戻す
```

### なぜ m_mutex を手放すのか

sync 通知は `Engine::syncNotify()` を通り、そこは `m_mutex` を取る。engine スレッドが
握ったまま待つと、通知が永久に届かない。そのため `waitWhileUnlocked()` が待っている間だけ
解放する。

この解放窓が成立する条件は `m_isSynchronizing` の宣言 (engine.h) にまとめてある。要点:

- engine スレッドは駐機中に何も触らないので、`m_mutex` が守る状態は一貫したまま
- `setFocus()` / `setLockState()` / `setShow()` はこのフラグを見て **false を返し通知を捨てる**。
  再送はない。フォーカスは `checkFocusWindow()` が次のイベントで再導出するので復帰するが、
  ロック状態は次のロックキーまで古いまま残る
- `applySetting()` は同じ engine スレッドのイベントループからしか到達しないため走れない

`m_mutex` は `recursive_mutex` である。**深度 2 以上で `funcSync()` に到達すると
`unlock()` が解放にならず**、通知が届かないまま黙って固まる。`ScopedUnlock` (engine.h) が
深度 1 を ASSERT するのはこのため。深度は `Lock` (engine.h) が維持しており、
`m_mutex` を取るときは `std::lock_guard` ではなく必ず `Lock` を使う。

### 待ちの終わり方

`waitWhileUnlocked()` は `m_eSync` と `m_eShutdown` の 2 つを `WaitForMultipleObjects` で待つ。

| 結果 | 契機 | 挙動 |
|---|---|---|
| `Signaled` | 対象アプリから sync 通知が返った | 正常。ログに `* synced: waited N ms, started hh:mm:ss.SSS` (Debug) を出してキーシーケンスを続行 |
| `Timeout` | 5 秒経過 | ログに `* sync timed out: waited 5000 ms, started hh:mm:ss.SSS` (Warn) を出してキーシーケンスを続行 |
| `Aborted` | `signalStop()` が `m_eShutdown` をシグナル | `m_isAborting` を立て、キー生成を打ち切る |

`Aborted` が要る理由は終了処理にある。`~Mayu` は先に `uninstallMessageHook()` するので、
**終了中の `&Sync` には通知が絶対に返ってこない**。中断できなければ engine スレッドは必ず
5 秒駐機し、`cleanupAfterStop()` が入力キューを解放した後に復帰して null を触る。
`m_isAborting` は `generateKeyboardEvents()` と `generateKeySeqEvents()` が見ており、
フックが外れた後の無意味なキー注入も同時に止まる。

`&Wait` (`funcWait()`) も待つ対象がタイムアウトだけという違いを除き同じ仕組みを使う。
`Sleep()` ではないのは、まさにこの中断のためである。

### タイムアウトが起きる条件

- 対象アプリのメッセージループが詰まっている (重い処理中)
- フック DLL が注入されていない相手 — 昇格プロセス、ストアアプリ、ビット数不一致

コンソールウィンドウにフォーカスがある場合 (`m_isConsole`) は、待たずに最初から
`&Sync` をスキップするのでタイムアウトしない。

かつては **nyamy 自身の UI スレッドが忙しい**ことも原因になった。通知を UI スレッドの
APC で受けていたため、タスクトレイメニュー表示中や `ShellExecute()` 実行中は配送が止まり、
`&Sync` が必ずタイムアウトしていた。受信を専用スレッドに移したことで、この要因は消えている。

### `&ShellExecute` と `m_mutex`

`Engine::shellExecute()` (`function.cpp`) は UI スレッドで動くが、**`Lock` を取らない**。
`ShellExecute()` は復帰までに任意の時間がかかりうる — 到達不能なネットワークリソース、
UAC の確認待ち、シェル拡張の不具合、DDE 関連付けの相手が応答しない、など。
`m_mutex` を握ったまま詰まると engine スレッドがイベントごとに取る `Lock` (`engine.cpp`) が
止まって**リマップ処理全体が停止する**ためである。加えて `ShellExecute()` は内部でメッセージを
ポンプしうるので、`recursive_mutex` である `m_mutex` を保持したままの再入という上記の地雷も踏む。

ロックを外せるのは、引数を UI スレッドへ渡す前に engine スレッド側で解決してあるからである。
`funcShellExecute()` (`function.cpp`) が `StrExprArg` を `eval()` して
`ShellExecuteRequest` (`engine.h`) に文字列としてコピーし、その所有権を
`WM_APP_engineNotify` の `lParam` で渡す。UI スレッドは engine の状態を一切読まない。
この構造には副次的な効果が 2 つある。

- `Setting` へのポインタを跨いで持たないので、実行待ちの間に設定がリロードされても
  解放済みメモリを読まない
- `$Clipboard` / `$WindowClassName` がキーを押した時点の値で確定する

なお UI スレッド自体は `ShellExecute()` の間ブロックしたままで、タスクトレイやログ窓は
応答しない。これは意図的に据え置いている — `&Sync` の通知受信は既に専用スレッドへ
移してあるため UI の停滞ではタイムアウトせず、ワーカースレッド化は
`CoInitializeEx(STA)` や終了時のスレッド待ち合わせなど検証項目が増える割に
得られるものが小さいためである。

---

## 6. 主要関数・メソッド一覧

### hook.cpp

| 関数 | 役割 |
|------|------|
| `notify()` | 全通知の送出口。メールスロット、開けなければ WM_COPYDATA |
| `notifySetFocus()` | フォーカス変化を nyamy.exe へ通知 |
| `notifySync()` | sync キー検出を nyamy.exe へ通知 (`&Sync` の完了) |
| `notifyLockState()` | ロックキー変化を nyamy.exe へ通知 |
| `getMessageProc()` | WH_GETMESSAGE。フォーカス / ロックキー / IME / sync キーを検出 |
| `callWndProc()` | WH_CALLWNDPROC。ウィンドウアクティブ化を検出 |
| `lowLevelMouseProc()` | WH_MOUSE_LL コールバック |
| `lowLevelKeyboardProc()` | WH_KEYBOARD_LL コールバック |
| `installMessageHook()` | WH_GETMESSAGE + WH_CALLWNDPROC を登録 (nyamy.exe / nyamyd32.exe 共用) |
| `uninstallMessageHook()` | 上記フックを解除 |
| `installKeyboardHook()` | WH_KEYBOARD_LL フックを登録/解除 |
| `installMouseHook()` | WH_MOUSE_LL フックを登録/解除 |

### yamyd.cpp

| 関数 | 役割 |
|------|------|
| `wWinMain()` | MUTEX_YAMYD_BLOCKER を取得後 `installMessageHook(0)` で nyamy32.dll をグローバル注入。nyamy.exe が mutex を解放したら `uninstallMessageHook()` して終了 |

### engine.cpp

| 関数/メソッド | 役割 |
|-------------|------|
| `Engine::checkFocusWindow()` | フォーカスウィンドウ確認・キーマップ更新 |
| `Engine::generateKeyEvent()` | キーイベント最終生成 |
| `Engine::generateEvents()` | アクションシーケンス処理 |
| `Engine::generateActionEvents()` | アクション実行 |
| `Engine::generateKeySeqEvents()` | キーシーケンス処理。`m_isAborting` で打ち切る |
| `Engine::generateKeyboardEvents()` | キーボードイベント生成コア。`m_adhocKeySeq` セット時はキーマップ検索をスキップし Part_all で実行。`m_isAborting` で打ち切る |
| `Engine::beginGeneratingKeyboardEvents()` | イベント生成エントリ (再帰ガードリセット / prefix 処理 / before_key_down・after_key_up) |
| `Engine::injectInput()` | 入力イベントを `OsInput` へ渡して再注入する。E1 の擬似 MakeCode をマウスのボタンとホイールに読み替える |
| `Engine::resyncKeyStates()` | OS のキー状態と食い違った押下マークを落とす (エンジンは押下・OS は解放) |
| `Engine::enable()` / `foregroundChanged()` / `desktopSwitched()` / `unlocked()` | 一時停止・前面のウィンドウやデスクトップの変化・ロック解除を UI スレッドから伝える。キー状態の後始末は engine スレッドの `handleRequests()` が行う ([input-injection.md](input-injection.md) 4 章) |
| `Engine::releaseStuckKey()` | 逆向きの食い違い (エンジンは解放・OS は押下) を直す。`handleKeyInput()` が、押下がフックを通らなかったキーに対して呼ぶ |
| `Engine::injectRelease()` / `resendLostReleases()` | 修飾キーの解放を注入し、OS が従ったのを確認できなければ、次のキーイベントの前に送り直す |
| `Engine::waitWhileUnlocked()` | `m_mutex` を解放して待つ (`&Sync` / `&Wait` 共通)。シャットダウンで中断 |
| `Engine::keyboardDetour(KBDLLHOOKSTRUCT*)` | フックコールバック → キューイング |
| `Engine::mouseDetour(WPARAM, MSLLHOOKSTRUCT*)` | マウスコールバック → 擬似キー変換 |
| `Engine::keyboardHandler()` | キュー処理メインループ (専用スレッド) |
| `Engine::handleKeyInput()` | キーイベント 1 件分の処理 (キーの検索からイベント生成まで) |
| `Engine::start()` | スレッド起動・`m_eShutdown` / `m_isAborting` をリセット |
| `Engine::signalStop()` | InputHandler 停止 + `m_eShutdown` / `m_isStopping` をシグナル |
| `Engine::cleanupAfterStop()` | 入力キューとハンドルを解体 (全プロデューサ停止確認後) |
| `Engine::applySetting()` | 新しい Setting を適用 (engine スレッド専用) |
| `Engine::scheduleSetting()` | Setting をキューに投入 (UI スレッドから) |
| `Engine::scheduleAdHocKeySeq()` | AdHocKeySeq をキューに投入 |
| `Engine::reconstructCurrentFromContext()` | TriggerInfo から Current を復元 (ExecKeySeq 用) |
| `Engine::setFocus()` | フォーカス情報をエンジンへ反映。`m_isSynchronizing` 中は false を返して破棄 |
| `Engine::setLockState()` | ロック状態を反映。同上 |
| `Engine::setShow()` | 最大化/最小化状態を反映。同上 |
| `Engine::syncNotify()` | sync 通知を受けて `m_eSync` をシグナル |

### os_input.h / win32_input.cpp

`OsInput` は、エンジンから見た OS のキーボードとマウス。`Win32Input` がその実装で、エンジンは `Win32Input` を知らない。

| 関数/メソッド | 役割 |
|-------------|------|
| `sendKey()` / `sendVirtualKey()` | キーの押下と解放。後者は `&VK` 用 |
| `sendButton()` / `sendWheel()` | マウスのボタンとホイール |
| `keyState()` / `buttonState()` | OS から見て押されているか。照会できないものは `Unknown` |
| `isOutOfReach()` | そのウィンドウが前面にある間、注入もキーボードフックも効かないか (昇格ウィンドウなど)。どのスレッドからでも呼べる |
| `isInjectionBlocked()` | 注入が UIPI で破棄される状態か ([input-injection.md](input-injection.md) 1 章)。マウスフックのスレッド専用 |
| `cursorPos()` / `moveCursor()` | カーソル位置の取得と移動 |

### engine.h

| 定義 | 役割 |
|------|------|
| `Engine::Lock` | `m_mutex` のスコープロック。`m_mutexDepth` を維持する。`std::lock_guard` は使わない |
| `Engine::ScopedUnlock` | `m_mutex` を一時解放し、スコープ離脱で再取得。深度 1 を ASSERT |
| `m_isSynchronizing` | 解放窓が成立する条件をここに列挙している |
| `m_isAborting` | シャットダウンで待ちが切られた。キー生成を打ち切る |
| `m_eSync` / `m_eShutdown` | sync 通知 / シャットダウン合図 |
| `Engine::commandNotify()` | `&PostMessage` 調査用ログ。`Lock` → `Acquire` の順で取る |

### function.cpp

| 関数/メソッド | 役割 |
|-------------|------|
| `Engine::funcSync()` | `&Sync`。sync キーを注入し `m_eSync` を最大 5 秒待つ |
| `Engine::funcWait()` | `&Wait`。指定ミリ秒 (上限 5000) 駐機する |

### scripter_manager.cpp

| 関数/メソッド | 役割 |
|-------------|------|
| `ScripterManager::sendQuit()` | CtrlId::Quit 送信 + ctrl パイプ close (冪等) |
| `ScripterManager::stopReaders()` | 停止イベントをシグナルし、reader の読み取りを畳む (冪等) |
| `ScripterManager::forceStop()` | reader を止め、猶予付きで停止を待ち、残っていれば TerminateProcess |
| `ScripterManager::waitForPendingStart()` | 非同期 start/再起動タスクの完了待ち |
| `ScripterManager::collectHandles()` | プロセス + スレッドハンドルを配列に収集 |
| `ScripterManager::closeHandles()` | 全ハンドルを閉じて NULL/INVALID に初期化 |
| `ScripterManager::start(syms)` | std::async で launchScripter を起動 (再起動も兼ねる)。前回が完了していなければスキップ |
| `createNamedPipePair()` | 名前付きパイプを 1 本作る (nyamy 側 = サーバ端、読み取り側は overlapped) |
| `ScripterManager::launchScripter(syms)` | 起動済み scripter を forceStop してから新プロセスを起動し writeStart(syms) を送信 |
| `ScripterManager::setExecKeySeqCallback()` | ExecKeySeq 受信時のコールバックを登録 |
| `ScripterManager::execUserFunc()` | ExecUserFunc を scripter へ送信 |
| `ScripterManager::dataThread()` | CmdStream 読み取りスレッドエントリ |
| `ScripterManager::runReader()` | CmdProcessor でパイプを消費 |
| `ScripterManager::setPendingSetting()` | 完成した Setting を static な単一スロットへ move (旧 Setting はここで解放) |
| `ScripterManager::takePendingSetting()` | スロットから Setting を取り出す。空なら空ポインタ |
| `ScripterManager::clearPendingSetting()` | スロットを解放 (`~ScripterManager()` から呼ばれる) |
| `ScripterManager::msgThread()` | scripter ログ読み取りスレッドエントリ |

### nyamy_scripter.cpp (scripter/)

| 関数 | 役割 |
|------|------|
| `JobQueue` | ctrl スレッド → script スレッドのジョブ受け渡し。Start は保留 ExecUserFunc を破棄、ExecUserFunc は 64 件上限、Quit は末尾 |
| `nys_start()` | ctrl 読み出しスレッドを起こし、呼び出し元スレッドでジョブを実行。Quit 後は猶予内に終わらなければ自決 |
| `nys_set_quit_timeout()` | 自決までの猶予 [ms]。0 = 無効 (既定) |

### cmd_processor.cpp

| 関数/メソッド | 役割 |
|-------------|------|
| `CmdProcessor::onCommit()` | Commit コールバック登録 |
| `CmdProcessor::process()` | m_builder 初期化 + CmdStream 読み取り・Setting 構築ループ |
| `CmdProcessor::operator()(CmdArgsExecKeySeq)` | ExecKeySeq をマテリアライズして ExecKeySeq コールバックへ |
| `CmdProcessor::operator()(CmdArgsCommit)` | build() → m_builder.reset() → onCommit コールバック |

### mayu.cpp

| 箇所 | 役割 |
|------|------|
| `WM_APP_scripterSettingReady` 定義 | メッセージ ID 定数 (`ScripterManager::WM_ScripterSettingReady` から導出) |
| `notifyReader()` | 通知受信スレッド本体。メールスロットをブロッキング `ReadFile` |
| `startNotifyReader()` | 受信スレッド起動 (`messageLoop()` の先頭) |
| `stopNotifyReader()` | `CancelIoEx` で読み取りを解除しスレッドを回収。確認できなければ残す |
| `notifyHandler()` | Notify 種別に応じて `Engine::setFocus()` などを呼び出し。受信スレッドと UI スレッドから同時に呼ばれうる |
| `WM_COPYDATA` ハンドラ | メールスロットを開けなかった DLL からのフォールバック受信 → `notifyHandler()` |
| `WM_APP_scripterSettingReady` ハンドラ | `ScripterManager::takePendingSetting()` で Setting 受け取り → `Engine::scheduleSetting()` で engine スレッドへ委譲 |
| `m_scripter->start(...)` | 初回起動時・リロード時に scripter を (再)起動 |
| `installMessageHook()` 呼び出し | nyamy64.dll を 64-bit プロセスへグローバル注入 |
| nyamyd32 起動 | `CreateMutex(MUTEX_YAMYD_BLOCKER)` + `CreateProcess("nyamyd32")` |
| `~Mayu()` | 終了フロー (「7. 終了フロー」参照) |

---

## 7. 終了フロー

`~Mayu` は「合図はまとめて出し、待ちは並列に、解体は停止を確認してから」の順で進む。
中心にあるのは **reader スレッド (dataThread / msgThread) を確実に止めること**である。
生きたまま解体すると、閉じたハンドル・解放済みの `ScripterManager` / ログストリーム /
tasktray ウィンドウ、そして Engine の入力キューを触りにいく。

| フェーズ | 実施内容 | 対象 |
|---------|---------|------|
| 0 | `uninstallMessageHook()` → `stopNotifyReader()` (mayu.cpp) | メッセージフック / 通知受信スレッド |
| A | `ReleaseMutex(m_hMutexYamyd)` / `waitForPendingStart()` + `sendQuit()` + `stopReaders()` | nyamyd32 / scripter / reader 2 本 |
| B | `postQuit()` → 3 秒待ち → `closeThread()` | InputHandler 2 本 (キーボード / マウス) |
| C | `SetEvent(m_eShutdown)` + `m_isStopping = true` + `SetEvent(m_readEvent)` | engine スレッド |
| D | `WaitForMultipleObjects(..., kScripterQuitGraceMillisec)` | nyamyd32 プロセス + scripter プロセス + reader 2 本 + engine スレッド |
| 確認 | `forceStop(0)` — 残っていれば `TerminateProcess` | scripter |
| 解体 | `closeHandles()` / `m_scripter.reset()` / `cleanupAfterStop()` | ハンドル・入力キュー |

B と C は `Engine::signalStop()` が担う。A で合図だけ先に出しておくので、D の待ちは
全対象が並列に進んだ結果を受け取るだけになる。

フェーズ 0 が最初に来るのは、フックを外せば新しい通知が生まれなくなり、受信を止めれば
解体中の engine に通知が届かなくなるためである。順序が逆だと、止めたはずの engine を
通知が叩く。

### engine スレッドの合図が 2 つある理由

Phase C が `m_eShutdown` と `m_readEvent` の両方を立てるのは、engine スレッドの
止まり方が 2 通りあるから。

- **キュー待ち**: 通常はここ。`m_readEvent` で起きて `m_isStopping` を見て抜ける
- **`&Sync` / `&Wait` で駐機中**: キーシーケンスの途中。`m_readEvent` では起きない

後者を `m_eShutdown` が拾う。終了処理はフェーズ 0 でフックを外しており、
**終了中の `&Sync` に通知は絶対返ってこない**ため、これがないと engine スレッドは
必ず 5 秒駐機する。Phase D の猶予 `kScripterQuitGraceMillisec` も 5000ms なので
追い越しが起き、`cleanupAfterStop()` が解放した入力キューを復帰後の engine スレッドが
触ることになる。

### 入力キューの生存期間

Phase C は**キューを破棄しない**。`m_isStopping` を立てるだけで、破棄は `cleanupAfterStop()`
まで遅らせる。理由はプロデューサの寿命にある。

| プロデューサ | 経路 | 止まるタイミング |
|---|---|---|
| InputHandler スレッド | `keyboardDetour()` / `mouseDetour()` | Phase B |
| scripter data スレッド | `scheduleAdHocKeySeq()` | `forceStop()` が戻った時点 |
| UI スレッド | `scheduleSetting()` | `~Mayu` 自身が UI スレッドなので構造的に起きない |

data スレッドは Phase C の時点ではまだ生きうる。ここでキューを破棄すると
`scheduleAdHocKeySeq()` が null 参照する。`cleanupAfterStop()` は `m_queueMutex` を
閉じる場所でもあり、もともと「reader スレッド停止確認済み」を前提としている関数なので、
キューの破棄をそこへ寄せることで制約 1 つで両方を賄える。

Phase C 以降に積まれた項目は誰にも読まれずに溜まるが、`cleanupAfterStop()` の破棄で
解放される。溜まる時間はシャットダウンの数百ミリ秒に限られる。

### scripter 側の停止 (3 段構え)

走り続けるスクリプトを中断する手段は存在しない (詳細は
[scripter-design/protocol.md の Quit](scripter-design/protocol.md#quit-0xff))。
プロセスを殺すことだけが停止手段である。ただし **reader スレッドの停止は
これとは独立**で、`stopReaders()` の停止イベントで畳まれる。

```mermaid
sequenceDiagram
    participant ui as nyamy UI スレッド
    participant ctrl as scripter ctrl スレッド
    participant scr as scripter script スレッド
    participant rd as nyamy reader スレッド

    ui->>ctrl: sendQuit() → Quit バイト + ctrl パイプ close
    ui->>rd: stopReaders() → 停止イベント<br/>(保留中の読み取りを CancelIoEx で畳む)
    ctrl->>scr: Job{Quit} をキュー末尾へ
    Note over ctrl: kScripterQuitTimeoutMillisec (3000ms) 待つ

    alt スクリプトが戻る (正常系)
        scr->>scr: on_quit() → プロセス正常終了 (0)
    else 戻らない
        ctrl->>ctrl: TerminateProcess(自プロセス) → 終了コード 2
    end

    ui->>ui: forceStop() が停止を確認 (最後の砦は nyamy 側の TerminateProcess)
```

scripter 側の自決 (段 2) が残るのは、**nyamy が先に落ちた場合**に暴走スクリプトを
抱えたプロセスが取り残されるのを防ぐためである。nyamy の reader を解放するため
ではない。
