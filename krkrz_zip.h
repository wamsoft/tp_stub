/**
 * zlib だけの小さな zip 読み込み (プラグイン共通)
 *
 * 資材をまとめた zip から必要な項目だけをメモリへ展開する用途向け。
 *
 * - 開いたときに読むのは目次だけ。項目は extract() のときに読むので、zip 全体を
 *   メモリに載せない
 * - 無圧縮と deflate に対応。ZIP64 と、先頭に別のデータが付いた zip も読める。
 *   CRC を確認する
 * - 名前は ASCII の大文字小文字と、'/' と '\' を区別しない (完全に一致する項目が優先)。
 *   文字コードの変換はしない (バイト列のまま比べる)
 * - 暗号化・そのほかの圧縮方式・分割 zip は扱わない。書き込みもしない
 *
 * tp_stub.h からは include しない。使うプラグインが自分で include して、zlib
 * (CMake なら ZLIB::ZLIB) をリンクする。全体が inline なので、複数のプラグインを
 * 本体へ静的に組み込んでもシンボルは衝突しない。
 */
#ifndef __KRKRZ_ZIP_H__
#define __KRKRZ_ZIP_H__

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <zlib.h>

#include "tp_stub.h"

namespace krkrz_zip {

struct Entry {
	std::string name;    //!< zip 内のパス (格納されているバイト列のまま)
	uint32_t flags;      //!< 汎用フラグ (bit 0 = 暗号化)
	uint32_t method;     //!< 圧縮方式 (0 = 無圧縮 / 8 = deflate)
	uint32_t crc;
	uint64_t packed;     //!< 圧縮後の大きさ
	uint64_t size;       //!< 展開後の大きさ
	uint64_t local;      //!< ローカルヘッダの位置
};

enum Result {
	RESULT_OK,
	RESULT_UNSUPPORTED,  //!< 暗号化されているか、対応していない圧縮方式
	RESULT_BROKEN        //!< 壊れている (CRC の不一致を含む) か、読めない
};

class Reader {
public:
	Reader() : stream(nullptr), total(0) {}
	~Reader() { close(); }
	Reader(const Reader &) = delete;
	Reader &operator=(const Reader &) = delete;

	/**
	 * 開いて目次を読む。xp3 の中の zip も開ける
	 * @param storage 吉里吉里のストレージ名
	 * @return 成功したら true (開けないとき・zip でないときは false。例外は出さない)
	 */
	bool open(const ttstr &storage)
	{
		close();
		try {
			stream = TVPCreateStream(storage, TJS_BS_READ);
			if (stream) {
				total = stream->GetSize();
				if (readDirectory()) return true;
			}
		} catch (...) {
		}
		close();
		return false;
	}

	void close()
	{
		entries.clear();
		total = 0;
		if (stream) {
			stream->Destruct();
			stream = nullptr;
		}
	}

	bool isOpened() const { return stream != nullptr; }

	const std::vector<Entry> &list() const { return entries; }

	//! 名前で探す。無ければ nullptr
	const Entry *find(const std::string &name) const
	{
		const Entry *found = nullptr;
		for (const Entry &e : entries) {
			if (e.name == name) return &e;
			if (!found && sameName(e.name, name)) found = &e;
		}
		return found;
	}

	//! メモリへ展開する。失敗したとき out は空になる (例外は出さない)
	Result extract(const Entry &e, std::vector<tjs_uint8> &out)
	{
		Result r = RESULT_BROKEN;
		try {
			r = extractTo(e, out);
		} catch (...) {
		}
		if (r != RESULT_OK) out.clear();
		return r;
	}

private:
	iTJSBinaryStream *stream;
	uint64_t total;
	std::vector<Entry> entries;

	static uint32_t u16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
	static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }
	static uint64_t u64(const uint8_t *p) { return u32(p) | (uint64_t)u32(p + 4) << 32; }

	static char fold(char c)
	{
		return c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c == '\\' ? '/' : c;
	}

	static bool sameName(const std::string &a, const std::string &b)
	{
		if (a.size() != b.size()) return false;
		for (size_t i = 0; i < a.size(); i++) {
			if (fold(a[i]) != fold(b[i])) return false;
		}
		return true;
	}

	bool readAt(uint64_t pos, void *buf, size_t size)
	{
		if (pos > total || size > total - pos) return false;
		if (stream->Seek((tjs_int64)pos, TJS_BS_SEEK_SET) != pos) return false;
		uint8_t *p = (uint8_t *)buf;
		while (size > 0) {
			const tjs_uint n = (tjs_uint)(std::min<size_t>)(size, 0x40000000);
			const tjs_uint got = stream->Read(p, n);
			if (got == 0 || got > n) return false;
			p += got;
			size -= got;
		}
		return true;
	}

	bool readDirectory()
	{
		// 末尾の «目次の終わり» (22 バイト + コメント) を後ろから探す
		if (total < 22) return false;
		std::vector<uint8_t> t((size_t)(std::min<uint64_t>)(total, 22 + 0xffff + 20));
		const uint64_t base = total - t.size();
		if (!readAt(base, t.data(), t.size())) return false;
		size_t e = t.size() - 22;
		while (u32(&t[e]) != 0x06054b50 || u16(&t[e + 20]) > t.size() - 22 - e) {
			if (e-- == 0) return false;
		}
		uint64_t count = u16(&t[e + 10]);
		uint64_t size = u32(&t[e + 12]);
		uint64_t offset = u32(&t[e + 16]);
		uint64_t end = base + e;   // 目次の直後の位置

		if (count == 0xffff || size == 0xffffffff || offset == 0xffffffff) {
			// ZIP64 なら直前に «ZIP64 の目次の終わり» を指す 20 バイトがある
			if (e >= 20 && u32(&t[e - 20]) == 0x07064b50) {
				uint8_t b[56];
				const uint64_t pos = u64(&t[e - 12]);
				if (!readAt(pos, b, sizeof b) || u32(b) != 0x06064b50) return false;
				count = u64(b + 32);
				size = u64(b + 40);
				offset = u64(b + 48);
				end = pos;
			}
		}
		if (size > end || offset > end - size || size > 0x10000000) return false;

		// 先頭に別のデータが付いていると、記録された位置がその分だけずれている
		const uint64_t shift = end - size - offset;
		std::vector<uint8_t> d((size_t)size);
		if (size && !readAt(offset + shift, d.data(), d.size())) return false;

		size_t p = 0;
		for (; count > 0; count--) {
			if (d.size() - p < 46 || u32(&d[p]) != 0x02014b50) return false;
			const size_t nameLen = u16(&d[p + 28]);
			const size_t extraLen = u16(&d[p + 30]);
			const size_t commentLen = u16(&d[p + 32]);
			if (d.size() - p - 46 < nameLen + extraLen + commentLen) return false;

			Entry en;
			en.name.assign((const char *)d.data() + p + 46, nameLen);
			en.flags = u16(&d[p + 8]);
			en.method = u16(&d[p + 10]);
			en.crc = u32(&d[p + 16]);
			en.packed = u32(&d[p + 20]);
			en.size = u32(&d[p + 24]);
			en.local = u32(&d[p + 42]);
			readZip64Extra(d.data() + p + 46 + nameLen, extraLen, en);
			if (en.local > total - shift) return false;
			en.local += shift;
			entries.push_back(std::move(en));
			p += 46 + nameLen + extraLen + commentLen;
		}
		return true;
	}

	//! 32bit に収まらなかった値を拡張領域から読む
	static void readZip64Extra(const uint8_t *p, size_t len, Entry &en)
	{
		while (len >= 4) {
			const size_t s = u16(p + 2);
			if (s > len - 4) return;
			if (u16(p) == 1) {
				const uint8_t *q = p + 4;
				size_t rest = s;
				uint64_t *values[] = { &en.size, &en.packed, &en.local };
				for (uint64_t *v : values) {
					if (*v == 0xffffffff && rest >= 8) {
						*v = u64(q);
						q += 8;
						rest -= 8;
					}
				}
				return;
			}
			p += 4 + s;
			len -= 4 + s;
		}
	}

	Result extractTo(const Entry &e, std::vector<tjs_uint8> &out)
	{
		out.clear();
		if (!stream) return RESULT_BROKEN;
		if ((e.flags & 1) || (e.method != 0 && e.method != Z_DEFLATED)) return RESULT_UNSUPPORTED;

		uint8_t h[30];
		if (!readAt(e.local, h, sizeof h) || u32(h) != 0x04034b50) return RESULT_BROKEN;
		uint64_t pos = e.local + 30 + u16(h + 26) + u16(h + 28);
		if (pos > total || e.packed > total - pos) return RESULT_BROKEN;

		// deflate の圧縮率は最大でも約 1032 倍。壊れた目次で巨大な領域を取らないように、
		// 確保する前にありえない大きさを弾く
		if (e.method == 0 ? e.size != e.packed : e.size / 1032 > e.packed) return RESULT_BROKEN;
		if (e.size > SIZE_MAX / 2) return RESULT_BROKEN;
		out.resize((size_t)e.size);

		if (e.method == 0) {
			if (!out.empty() && !readAt(pos, out.data(), out.size())) return RESULT_BROKEN;
		} else if (!inflateTo(pos, e.packed, out)) {
			return RESULT_BROKEN;
		}

		uLong crc = crc32(0, Z_NULL, 0);
		for (size_t i = 0; i < out.size();) {
			const uInt n = (uInt)(std::min<size_t>)(out.size() - i, 0x40000000);
			crc = crc32(crc, out.data() + i, n);
			i += n;
		}
		return crc == e.crc ? RESULT_OK : RESULT_BROKEN;
	}

	bool inflateTo(uint64_t pos, uint64_t packed, std::vector<tjs_uint8> &out)
	{
		struct Inflater {
			z_stream z;
			bool ok;
			Inflater() : z() { ok = inflateInit2(&z, -MAX_WBITS) == Z_OK; }
			~Inflater() { if (ok) inflateEnd(&z); }
		} inf;
		if (!inf.ok) return false;

		std::vector<uint8_t> in(65536);
		z_stream &z = inf.z;
		uint8_t dummy;
		size_t left = out.size();
		z.next_out = left ? out.data() : &dummy;
		int r = Z_OK;
		while (r == Z_OK) {
			if (z.avail_in == 0 && packed > 0) {
				const size_t n = (size_t)(std::min<uint64_t>)(packed, in.size());
				if (!readAt(pos, in.data(), n)) return false;
				pos += n;
				packed -= n;
				z.next_in = in.data();
				z.avail_in = (uInt)n;
			}
			if (z.avail_out == 0 && left > 0) {
				z.avail_out = (uInt)(std::min<size_t>)(left, 0x40000000);
				left -= z.avail_out;
			}
			// 進めなくなると Z_BUF_ERROR になって抜ける
			r = inflate(&z, Z_NO_FLUSH);
		}
		return r == Z_STREAM_END && left == 0 && z.avail_out == 0;
	}
};

} // namespace krkrz_zip

#endif // __KRKRZ_ZIP_H__
