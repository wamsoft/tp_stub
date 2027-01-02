/**
 * 重さを付けてログを出す (プラグイン共通)
 *
 * 本体の TVPAddLeveledLog / TVPIsLogLevelEnabled を使う。この 2 つが無い古い本体では、
 * 警告以上を TVPAddImportantLog、情報を TVPAddLog で出し、デバッグ以下は出さない。
 * tp_stub.h の同名の関数を直接呼ぶと、古い本体では例外になるので、こちらを使うこと。
 *
 * tp_stub.h からは include しない。使うプラグインが自分で include する。
 * 全体が inline なので、複数のプラグインを本体へ静的に組み込んでもシンボルは衝突しない。
 *
 *   #include "krkrz_log.h"
 *
 *   KRKRZ_LOG_ERROR(ttstr(TJS_W("cannot open: ")) + name);
 *   KRKRZ_LOG_DEBUG(dumpState());                // 出ないときは引数も評価しない
 *
 * 行は "[出どころ] 本文" になる。出どころは krkrz_plugin() で作ったプラグインならプラグイン名
 * (KRKRZ_PLUGIN_NAME)。別の名前にするときは、include の前 (ncbind.hpp / simplebinder.hpp も
 * この中で include するので、それより前) に KRKRZ_LOG_SOURCE を TJS_W("名前") で定義する。
 *
 * 重さの目安:
 *   CRITICAL  続けられない
 *   ERROR     頼まれた処理ができなかった
 *   WARNING   代わりの方法で続けた / 使い方が誤っていそう
 *   INFO      利用者が知りたい節目 (選ばれた方式や版など)。起動ごとに数行まで
 *   DEBUG     途中経過や値。既定では出ない
 *   VERBOSE   毎フレーム出るような細かいもの
 */
#ifndef __KRKRZ_LOG_H__
#define __KRKRZ_LOG_H__

#include "tp_stub.h"

namespace krkrz_log {

/// 本体の TVPLogLevel と同じ値
enum Level {
	VERBOSE  = 0,
	DEBUG_   = 1,  // DEBUG はマクロ定義とぶつかることがある
	INFO     = 2,
	WARNING  = 3,
	ERROR_   = 4,  // ERROR は windows.h のマクロ
	CRITICAL = 5
};

typedef void (STDCALL *AddFunc)(tjs_int, const ttstr &, const ttstr &);
typedef bool (STDCALL *EnabledFunc)(tjs_int);

inline AddFunc GetAddFunc()
{
	static AddFunc func = (AddFunc)TVPQueryImportFuncPtr(
		"void ::TVPAddLeveledLog(tjs_int,const ttstr &,const ttstr &)");
	return func;
}

inline EnabledFunc GetEnabledFunc()
{
	static EnabledFunc func = (EnabledFunc)TVPQueryImportFuncPtr(
		"bool ::TVPIsLogLevelEnabled(tjs_int)");
	return func;
}

/// この重さの行が出るか。本文を作るのが重いときに先に確かめる
inline bool IsEnabled(Level level)
{
	EnabledFunc func = GetEnabledFunc();
	return func ? func((tjs_int)level) : level >= INFO;
}

/// 1 行出す。source (出どころ) は空でもよい
inline void Write(Level level, const ttstr &source, const ttstr &line)
{
	if (AddFunc func = GetAddFunc()) {
		func((tjs_int)level, source, line);
		return;
	}
	if (level < INFO) return;
	ttstr text(line);
	if (!source.IsEmpty()) text = ttstr(TJS_W("[")) + source + TJS_W("] ") + line;
	if (level >= WARNING) TVPAddImportantLog(text);
	else TVPAddLog(text);
}

} // namespace krkrz_log

#define KRKRZ_LOG_TOSTR2(x) TJS_W(#x)
#define KRKRZ_LOG_TOSTR(x)  KRKRZ_LOG_TOSTR2(x)
#ifndef KRKRZ_LOG_SOURCE
#ifdef KRKRZ_PLUGIN_NAME
#define KRKRZ_LOG_SOURCE KRKRZ_LOG_TOSTR(KRKRZ_PLUGIN_NAME)
#else
#define KRKRZ_LOG_SOURCE TJS_W("")
#endif
#endif

#define KRKRZ_LOG_IMPL(level, line) do { \
	if (::krkrz_log::IsEnabled(level)) ::krkrz_log::Write(level, ttstr(KRKRZ_LOG_SOURCE), ttstr(line)); \
} while (0)

#define KRKRZ_LOG_CRITICAL(line) KRKRZ_LOG_IMPL(::krkrz_log::CRITICAL, line)
#define KRKRZ_LOG_ERROR(line)    KRKRZ_LOG_IMPL(::krkrz_log::ERROR_, line)
#define KRKRZ_LOG_WARNING(line)  KRKRZ_LOG_IMPL(::krkrz_log::WARNING, line)
#define KRKRZ_LOG_INFO(line)     KRKRZ_LOG_IMPL(::krkrz_log::INFO, line)
#define KRKRZ_LOG_DEBUG(line)    KRKRZ_LOG_IMPL(::krkrz_log::DEBUG_, line)
#define KRKRZ_LOG_VERBOSE(line)  KRKRZ_LOG_IMPL(::krkrz_log::VERBOSE, line)

#endif // __KRKRZ_LOG_H__
