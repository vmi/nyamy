# ビルドシステム変更仕様

## 現在の構成

```
proj/
  nyamy.sln                      — ソリューション
  nyamy.vcxproj                  — nyamy.exe (NYamy本体、x64 のみ)
  nyamy32dll.vcxproj             — nyamy32.dll (32bit フック DLL)
  nyamy64dll.vcxproj             — nyamy64.dll (64bit フック DLL)
  nyamy-scripter-dll.vcxproj     — nyamy-scripter.dll (公開 C API + .mayu コンパイラ, DynamicLibrary)
  nyamy-scripter.vcxproj         — nyamy-scripter.exe (mruby 内蔵 EXE, 上記 DLL を ProjectReference)
  makefunc.vcxproj               — ビルド時コード生成 (functions.h)
  makedoc.vcxproj                — マニュアルの HTML 生成
  distrib.vcxproj                — 配布パッケージ作成
  nyamyd32.vcxproj               — 32bit アプリへの nyamy32.dll フック注入用
  nyamy-tests.vcxproj            — 単体テスト (tests/core)
  nyamy-engine-tests.vcxproj     — 単体テスト (tests/engine)
  nyamy-scripter-tests.vcxproj   — 結合テスト (tests/scripter)
```

---

## DLL / EXE の関係

`nyamy-scripter.dll` が公開 C API (`nys_*`) と .mayu コンパイラ本体を持つ。
`nyamy-scripter.exe` は `mruby_main.cpp` / `mruby_binding.cpp` / `cli_options.cpp` のみをコンパイルした
薄いラッパーで、`<ProjectReference>` で DLL を参照して C API を import する。
そのため EXE の実行には `nyamy-scripter.dll` が必須
(`tools/makedistrib.ps1` の `$files` に列挙されており配布パッケージに同梱される)。
FFI クライアント (Python/Ruby) は EXE を介さず DLL を直接ロードする。

エクスポート切り替えは `nyamy_scripter.cpp` が `#include` 前に `_NYAMY_SCRIPTER_IMPL` を
定義することで行う (`NYS_API` = `__declspec(dllexport)`)。DLL を import する側 (mruby ラッパーや
FFI) では未定義なので `__declspec(dllimport)` になる。

## CRT に関する注意

現状は DLL / EXE ともに `/MD` (MultiThreadedDLL) を使用している。
将来 FFI 経由で外部スクリプトが C API (`nys_*`) を使う場合は CRT 境界に注意が必要。
DLL 内部で確保したメモリは DLL 内部で解放すること。

---

## 将来の変更予定

プロジェクト名・GUID・TargetName は変更しない予定。
