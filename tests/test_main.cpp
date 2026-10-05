// Tests for ../main.cpp.
//
// main.cpp is a single translation unit with its own main(), so it is included
// here directly with main() renamed. Every parser takes an std::ifstream&, so
// the unit tests write small synthetic big-endian byte buffers to temp files.

#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#define main main_under_test
#include "../main.cpp"
#undef main

#ifndef REPO_ROOT
#define REPO_ROOT ".."
#endif

// ---------------------------------------------------------------------------
// Minimal test harness
// ---------------------------------------------------------------------------

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                          \
  do {                                                                       \
    ++g_checks;                                                              \
    if (!(cond)) {                                                           \
      ++g_failures;                                                          \
      std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << ": " #cond    \
                << "\n";                                                     \
    }                                                                        \
  } while (0)

#define CHECK_EQ(actual, expected)                                           \
  do {                                                                       \
    ++g_checks;                                                              \
    auto a_ = (actual);                                                      \
    auto e_ = (expected);                                                    \
    if (!(a_ == e_)) {                                                       \
      ++g_failures;                                                          \
      std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << ": " #actual  \
                << " == " #expected " (got " << +a_ << ", expected " << +e_  \
                << ")\n";                                                    \
    }                                                                        \
  } while (0)

#define CHECK_THROWS(expr, substring)                                        \
  do {                                                                       \
    ++g_checks;                                                              \
    bool threw_ = false;                                                     \
    try {                                                                    \
      (void)(expr);                                                          \
    } catch (const std::runtime_error &e_) {                                 \
      threw_ = true;                                                         \
      if (std::string(e_.what()).find(substring) == std::string::npos) {     \
        ++g_failures;                                                        \
        std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << ": " #expr  \
                  << " threw \"" << e_.what() << "\", expected \""           \
                  << substring << "\"\n";                                    \
      }                                                                      \
    }                                                                        \
    if (!threw_) {                                                           \
      ++g_failures;                                                          \
      std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << ": " #expr    \
                << " did not throw\n";                                       \
    }                                                                        \
  } while (0)

// ---------------------------------------------------------------------------
// Helpers for building big-endian binary fixtures
// ---------------------------------------------------------------------------

struct Bytes {
  std::vector<uint8_t> data;

  Bytes &u8(uint8_t v) {
    data.push_back(v);
    return *this;
  }
  Bytes &u16(uint16_t v) { return u8(uint8_t(v >> 8)).u8(uint8_t(v)); }
  Bytes &i16(int16_t v) { return u16(uint16_t(v)); }
  Bytes &u32(uint32_t v) { return u16(uint16_t(v >> 16)).u16(uint16_t(v)); }
  Bytes &tag(const std::string &t) {
    for (char c : t) data.push_back(uint8_t(c));
    return *this;
  }
  Bytes &padTo(size_t size) {
    if (data.size() < size) data.resize(size, 0);
    return *this;
  }
  Bytes &append(const Bytes &other) {
    data.insert(data.end(), other.data.begin(), other.data.end());
    return *this;
  }
  size_t size() const { return data.size(); }
};

// Writes bytes to a unique temp file and removes it when destroyed.
struct TempFile {
  std::filesystem::path path;

  explicit TempFile(const Bytes &bytes) {
    static int counter = 0;
    path = std::filesystem::temp_directory_path() /
           ("font_rendering_test_" + std::to_string(getpid()) + "_" +
            std::to_string(counter++) + ".bin");
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(bytes.data.data()),
              std::streamsize(bytes.data.size()));
  }
  ~TempFile() { std::filesystem::remove(path); }

  std::ifstream open() const { return std::ifstream(path, std::ios::binary); }
};

TableRecord makeRecord(const std::string &tag, uint32_t offset,
                       uint32_t length) {
  TableRecord r;
  r.tag = tag;
  r.offset = offset;
  r.length = length;
  return r;
}

// Serializes a cmap format 4 subtable. `length` defaults to the correct size.
Bytes format4Bytes(const std::vector<uint16_t> &endCode,
                   const std::vector<uint16_t> &startCode,
                   const std::vector<int16_t> &idDelta,
                   const std::vector<uint16_t> &idRangeOffset,
                   const std::vector<uint16_t> &glyphIdArray,
                   int lengthOverride = -1, uint16_t reservedPad = 0,
                   int segCountX2Override = -1, uint16_t format = 4) {
  const uint16_t segCountX2 =
      segCountX2Override >= 0 ? uint16_t(segCountX2Override)
                              : uint16_t(endCode.size() * 2);
  const uint16_t length =
      lengthOverride >= 0
          ? uint16_t(lengthOverride)
          : uint16_t(16 + 8 * endCode.size() + 2 * glyphIdArray.size());
  Bytes b;
  b.u16(format).u16(length).u16(0 /*language*/).u16(segCountX2);
  b.u16(0).u16(0).u16(0); // searchRange, entrySelector, rangeShift
  for (auto v : endCode) b.u16(v);
  b.u16(reservedPad);
  for (auto v : startCode) b.u16(v);
  for (auto v : idDelta) b.i16(v);
  for (auto v : idRangeOffset) b.u16(v);
  for (auto v : glyphIdArray) b.u16(v);
  return b;
}

// Segments used by several tests:
//   seg0: 'A'..'C'  -> contiguous, idDelta -29   ('A' -> 36)
//   seg1: 'a'..'b'  -> via glyphIdArray, idDelta 5 ('a' -> 100 + 5, 'b' -> 0)
//   seg2: 0xFFFF    -> required terminator, idDelta 1 (0xFFFF -> 0)
// For seg1 (i = 1, segCount = 3), idRangeOffset = 4 bytes points at
// glyphIdArray[0]: 1 - 3 + 4/2 + 0 == 0.
Bytes sampleFormat4() {
  return format4Bytes({0x43, 0x62, 0xFFFF}, {0x41, 0x61, 0xFFFF}, {-29, 5, 1},
                      {0, 4, 0}, {100, 0});
}

format4 sampleFormat4Struct() {
  format4 t;
  t.segCountX2 = 6;
  t.endCode = {0x43, 0x62, 0xFFFF};
  t.startCode = {0x41, 0x61, 0xFFFF};
  t.idDelta = {-29, 5, 1};
  t.idRangeOffset = {0, 4, 0};
  t.glyphIdArray = {100, 0};
  return t;
}

// ---------------------------------------------------------------------------
// require / primitive readers
// ---------------------------------------------------------------------------

void test_require() {
  require(true, "unused"); // must not throw
  CHECK_THROWS(require(false, "boom"), "boom");
}

void test_readU8() {
  TempFile f(Bytes().u8(0x00).u8(0x7F).u8(0x80).u8(0xFF));
  auto in = f.open();
  CHECK_EQ(readU8(in), 0x00);
  CHECK_EQ(readU8(in), 0x7F);
  CHECK_EQ(readU8(in), 0x80); // must not sign-extend
  CHECK_EQ(readU8(in), 0xFF);
  CHECK_THROWS(readU8(in), "failed to read u8");
}

void test_readU16BE() {
  TempFile f(Bytes().u8(0x12).u8(0x34).u8(0xFF).u8(0xFE).u8(0xAB));
  auto in = f.open();
  CHECK_EQ(readU16BE(in), 0x1234);
  CHECK_EQ(readU16BE(in), 0xFFFE);
  CHECK_THROWS(readU16BE(in), "failed to read u8"); // only one byte left
}

void test_readI16BE() {
  TempFile f(Bytes().u16(0x0001).u16(0x7FFF).u16(0x8000).u16(0xFFFF));
  auto in = f.open();
  CHECK_EQ(readI16BE(in), 1);
  CHECK_EQ(readI16BE(in), 32767);
  CHECK_EQ(readI16BE(in), -32768);
  CHECK_EQ(readI16BE(in), -1);
}

void test_readU32BE() {
  TempFile f(Bytes()
                 .u8(0x00).u8(0x01).u8(0x00).u8(0x00)
                 .u8(0xDE).u8(0xAD).u8(0xBE).u8(0xEF)
                 .u8(0x01).u8(0x02).u8(0x03));
  auto in = f.open();
  CHECK_EQ(readU32BE(in), 0x00010000u);
  CHECK_EQ(readU32BE(in), 0xDEADBEEFu);
  CHECK_THROWS(readU32BE(in), "failed to read u8"); // only three bytes left
}

void test_readTag() {
  TempFile f(Bytes().tag("cmap").tag("cvt ").tag("OS/2").tag("ab"));
  auto in = f.open();
  CHECK(readTag(in) == "cmap");
  CHECK(readTag(in) == "cvt "); // trailing space is part of the tag
  CHECK(readTag(in) == "OS/2");
  CHECK_THROWS(readTag(in), "failed to read table tag");
}

void test_seekTo() {
  TempFile f(Bytes().u8(10).u8(20).u8(30).u8(40));
  auto in = f.open();
  seekTo(in, 2);
  CHECK_EQ(readU8(in), 30);
  seekTo(in, 0);
  CHECK_EQ(readU8(in), 10);
  seekTo(in, 3);
  CHECK_EQ(readU8(in), 40);
}

void test_seekTo_failedStreamThrows() {
  TempFile f(Bytes().u8(1));
  auto in = f.open();
  readU8(in);
  CHECK_THROWS(readU8(in), "failed to read u8"); // sets failbit
  CHECK_THROWS(seekTo(in, 0), "failed to seek");
}

// ---------------------------------------------------------------------------
// Offset table / table directory
// ---------------------------------------------------------------------------

void test_readOffsetTable() {
  TempFile f(Bytes().u32(0x00010000).u16(18).u16(256).u16(4).u16(32));
  auto in = f.open();
  OffsetTable t = readOffsetTable(in);
  CHECK_EQ(t.sfntVersion, 0x00010000u);
  CHECK_EQ(t.numTables, 18);
  CHECK_EQ(t.searchRange, 256);
  CHECK_EQ(t.entrySelector, 4);
  CHECK_EQ(t.rangeShift, 32);
}

void test_readOffsetTable_truncated() {
  TempFile f(Bytes().u32(0x00010000).u16(1));
  auto in = f.open();
  CHECK_THROWS(readOffsetTable(in), "failed to read u8");
}

void test_readTableDirectory() {
  Bytes b;
  b.tag("head").u32(0x11111111).u32(100).u32(54);
  b.tag("cmap").u32(0x22222222).u32(200).u32(8044);
  TempFile f(b);
  auto in = f.open();
  auto tables = readTableDirectory(in, 2);
  CHECK_EQ(tables.size(), size_t(2));
  CHECK(tables.at("head").tag == "head");
  CHECK_EQ(tables.at("head").checksum, 0x11111111u);
  CHECK_EQ(tables.at("head").offset, 100u);
  CHECK_EQ(tables.at("head").length, 54u);
  CHECK_EQ(tables.at("cmap").checksum, 0x22222222u);
  CHECK_EQ(tables.at("cmap").offset, 200u);
  CHECK_EQ(tables.at("cmap").length, 8044u);
}

void test_readTableDirectory_empty() {
  TempFile f{Bytes()};
  auto in = f.open();
  CHECK(readTableDirectory(in, 0).empty());
}

void test_readTableDirectory_duplicateTagKeepsLast() {
  Bytes b;
  b.tag("head").u32(1).u32(10).u32(54);
  b.tag("head").u32(2).u32(20).u32(54);
  TempFile f(b);
  auto in = f.open();
  auto tables = readTableDirectory(in, 2);
  CHECK_EQ(tables.size(), size_t(1));
  CHECK_EQ(tables.at("head").offset, 20u);
}

void test_readTableDirectory_truncated() {
  Bytes b;
  b.tag("head").u32(1).u32(10); // missing length
  TempFile f(b);
  auto in = f.open();
  CHECK_THROWS(readTableDirectory(in, 1), "failed to read u8");
}

void test_requiredTable() {
  std::unordered_map<std::string, TableRecord> tables;
  tables["head"] = makeRecord("head", 42, 54);
  CHECK_EQ(requiredTable(tables, "head").offset, 42u);
  CHECK(&requiredTable(tables, "head") == &tables.at("head")); // no copy
  CHECK_THROWS(requiredTable(tables, "glyf"), "missing required table: glyf");
}

// ---------------------------------------------------------------------------
// readMetrics
// ---------------------------------------------------------------------------

struct MetricsFixture {
  Bytes bytes;
  std::unordered_map<std::string, TableRecord> tables;
};

// head at 0 (54 bytes), maxp at 64 (32 bytes), hhea at 128 (36 bytes).
MetricsFixture metricsFixture(int16_t indexToLocFormat,
                              uint16_t numberOfHMetrics) {
  MetricsFixture fx;
  Bytes &b = fx.bytes;

  b.padTo(18).u16(2048);                     // head.unitsPerEm
  b.padTo(50).i16(indexToLocFormat).u16(0);  // head.indexToLocFormat, glyphDataFormat
  b.padTo(64).u32(0x00010000).u16(1234);     // maxp.version, maxp.numGlyphs
  b.padTo(128).u32(0x00010000);              // hhea.version
  b.i16(1900).i16(-500).i16(90);             // ascender, descender, lineGap
  b.padTo(128 + 34).u16(numberOfHMetrics);   // hhea.numberOfHMetrics

  fx.tables["head"] = makeRecord("head", 0, 54);
  fx.tables["maxp"] = makeRecord("maxp", 64, 32);
  fx.tables["hhea"] = makeRecord("hhea", 128, 36);
  return fx;
}

void test_readMetrics() {
  auto fx = metricsFixture(1, 1200);
  TempFile f(fx.bytes);
  auto in = f.open();
  FontMetrics m = readMetrics(in, fx.tables);
  CHECK_EQ(m.unitsPerEm, 2048);
  CHECK_EQ(m.indexToLocFormat, 1);
  CHECK_EQ(m.numGlyphs, 1234);
  CHECK_EQ(m.ascender, 1900);
  CHECK_EQ(m.descender, -500);
  CHECK_EQ(m.lineGap, 90);
  CHECK_EQ(m.numberOfHMetrics, 1200);
}

void test_readMetrics_shortLocaFormat() {
  auto fx = metricsFixture(0, 1);
  TempFile f(fx.bytes);
  auto in = f.open();
  CHECK_EQ(readMetrics(in, fx.tables).indexToLocFormat, 0);
}

void test_readMetrics_invalidIndexToLocFormat() {
  for (int16_t format : {int16_t(2), int16_t(-1)}) {
    auto fx = metricsFixture(format, 1);
    TempFile f(fx.bytes);
    auto in = f.open();
    CHECK_THROWS(readMetrics(in, fx.tables), "unsupported indexToLocFormat");
  }
}

void test_readMetrics_zeroHMetrics() {
  auto fx = metricsFixture(0, 0);
  TempFile f(fx.bytes);
  auto in = f.open();
  CHECK_THROWS(readMetrics(in, fx.tables), "invalid numberOfHMetrics");
}

void test_readMetrics_missingTables() {
  for (const char *missing : {"head", "maxp", "hhea"}) {
    auto fx = metricsFixture(0, 1);
    fx.tables.erase(missing);
    TempFile f(fx.bytes);
    auto in = f.open();
    CHECK_THROWS(readMetrics(in, fx.tables),
                 std::string("missing required table: ") + missing);
  }
}

void test_readMetrics_truncatedTable() {
  auto fx = metricsFixture(0, 1);
  fx.bytes.data.resize(128 + 30); // cut hhea before numberOfHMetrics
  TempFile f(fx.bytes);
  auto in = f.open();
  CHECK_THROWS(readMetrics(in, fx.tables), "failed to read u8");
}

// ---------------------------------------------------------------------------
// readLoca
// ---------------------------------------------------------------------------

FontMetrics locaMetrics(int16_t format, uint16_t numGlyphs) {
  FontMetrics m;
  m.indexToLocFormat = format;
  m.numGlyphs = numGlyphs;
  return m;
}

void test_readLoca_shortFormatDoublesOffsets() {
  Bytes b;
  b.padTo(8).u16(0).u16(10).u16(10).u16(0x8000); // stored as offset / 2
  TempFile f(b);
  auto in = f.open();
  auto loca = readLoca(in, makeRecord("loca", 8, 8), locaMetrics(0, 3));
  CHECK_EQ(loca.size(), size_t(4)); // numGlyphs + 1
  CHECK_EQ(loca[0], 0u);
  CHECK_EQ(loca[1], 20u);
  CHECK_EQ(loca[2], 20u); // empty glyph
  CHECK_EQ(loca[3], 0x10000u); // must not overflow 16 bits
}

void test_readLoca_longFormat() {
  Bytes b;
  b.u32(0).u32(100).u32(0x00100000);
  TempFile f(b);
  auto in = f.open();
  auto loca = readLoca(in, makeRecord("loca", 0, 12), locaMetrics(1, 2));
  CHECK_EQ(loca.size(), size_t(3));
  CHECK_EQ(loca[0], 0u);
  CHECK_EQ(loca[1], 100u);
  CHECK_EQ(loca[2], 0x00100000u);
}

void test_readLoca_zeroGlyphs() {
  TempFile f(Bytes().u32(0));
  auto in = f.open();
  auto loca = readLoca(in, makeRecord("loca", 0, 4), locaMetrics(1, 0));
  CHECK_EQ(loca.size(), size_t(1));
}

void test_readLoca_unsorted() {
  TempFile f(Bytes().u32(0).u32(100).u32(50));
  auto in = f.open();
  CHECK_THROWS(readLoca(in, makeRecord("loca", 0, 12), locaMetrics(1, 2)),
               "loca offsets are not sorted");
}

void test_readLoca_truncated() {
  TempFile f(Bytes().u16(0).u16(1));
  auto in = f.open();
  CHECK_THROWS(readLoca(in, makeRecord("loca", 0, 4), locaMetrics(0, 2)),
               "failed to read u8");
}

// ---------------------------------------------------------------------------
// readCmap / readCmapFormat4 (record lookup)
// ---------------------------------------------------------------------------

void test_readCmap() {
  Bytes b;
  b.padTo(4); // cmap table starts at offset 4
  b.u16(0).u16(2);
  b.u16(0).u16(3).u32(20);
  b.u16(3).u16(10).u32(0x12345678);
  TempFile f(b);
  auto in = f.open();
  auto records = readCmap(in, makeRecord("cmap", 4, 20));
  CHECK_EQ(records.size(), size_t(2));
  CHECK_EQ(records[0].platformID, 0);
  CHECK_EQ(records[0].encodingID, 3);
  CHECK_EQ(records[0].offset, 20u);
  CHECK_EQ(records[1].platformID, 3);
  CHECK_EQ(records[1].encodingID, 10);
  CHECK_EQ(records[1].offset, 0x12345678u);
}

void test_readCmap_noSubtables() {
  TempFile f(Bytes().u16(0).u16(0));
  auto in = f.open();
  CHECK(readCmap(in, makeRecord("cmap", 0, 4)).empty());
}

void test_readCmap_truncated() {
  TempFile f(Bytes().u16(0).u16(2).u16(3).u16(1).u32(12));
  auto in = f.open();
  CHECK_THROWS(readCmap(in, makeRecord("cmap", 0, 12)), "failed to read u8");
}

void test_findFormat4Record_picksFirstFormat4() {
  // cmap header + 3 records, then subtables of format 12, 4, 4.
  Bytes b;
  b.u16(0).u16(3);
  b.u16(3).u16(10).u32(28); // format 12
  b.u16(0).u16(3).u32(32); // format 4
  b.u16(3).u16(1).u32(36); // format 4 (should not be chosen)
  b.padTo(28).u16(12);
  b.padTo(32).u16(4);
  b.padTo(36).u16(4);
  TempFile f(b);
  auto in = f.open();
  const TableRecord cmap = makeRecord("cmap", 0, uint32_t(b.size()));
  auto records = readCmap(in, cmap);
  CmapEncodingRecord r = readCmapFormat4(in, cmap, records);
  CHECK_EQ(r.platformID, 0);
  CHECK_EQ(r.encodingID, 3);
  CHECK_EQ(r.offset, 32u);
}

void test_findFormat4Record_none() {
  Bytes b;
  b.u16(0).u16(1).u16(3).u16(10).u32(12);
  b.padTo(12).u16(12);
  TempFile f(b);
  auto in = f.open();
  const TableRecord cmap = makeRecord("cmap", 0, uint32_t(b.size()));
  auto records = readCmap(in, cmap);
  CHECK_THROWS(readCmapFormat4(in, cmap, records),
               "no cmap format 4 subtable found");

  std::vector<CmapEncodingRecord> empty;
  CHECK_THROWS(readCmapFormat4(in, cmap, empty),
               "no cmap format 4 subtable found");
}

// ---------------------------------------------------------------------------
// readCmapFormat4 (subtable parsing)
// ---------------------------------------------------------------------------

void test_parseFormat4() {
  Bytes b;
  b.padTo(10); // cmap at 10, subtable at cmap + 6
  Bytes cmapBytes;
  cmapBytes.padTo(6).append(sampleFormat4());
  b.append(cmapBytes);
  TempFile f(b);
  auto in = f.open();
  const TableRecord cmap = makeRecord("cmap", 10, uint32_t(cmapBytes.size()));
  format4 t = readCmapFormat4(in, cmap, CmapEncodingRecord{3, 1, 6});

  CHECK_EQ(t.format, 4);
  CHECK_EQ(t.length, 44);
  CHECK_EQ(t.segCountX2, 6);
  CHECK_EQ(t.reservedPad, 0);
  CHECK(t.endCode == (std::vector<uint16_t>{0x43, 0x62, 0xFFFF}));
  CHECK(t.startCode == (std::vector<uint16_t>{0x41, 0x61, 0xFFFF}));
  CHECK(t.idDelta == (std::vector<int16_t>{-29, 5, 1}));
  CHECK(t.idRangeOffset == (std::vector<uint16_t>{0, 4, 0}));
  CHECK(t.glyphIdArray == (std::vector<uint16_t>{100, 0}));
}

void test_parseFormat4_noGlyphIdArray() {
  Bytes b = format4Bytes({0xFFFF}, {0xFFFF}, {1}, {0}, {});
  TempFile f(b);
  auto in = f.open();
  format4 t = readCmapFormat4(in, makeRecord("cmap", 0, uint32_t(b.size())),
                              CmapEncodingRecord{3, 1, 0});
  CHECK_EQ(t.length, 24);
  CHECK(t.glyphIdArray.empty());
}

format4 parseAt0(const Bytes &b, uint32_t cmapLength) {
  TempFile f(b);
  auto in = f.open();
  return readCmapFormat4(in, makeRecord("cmap", 0, cmapLength),
                         CmapEncodingRecord{3, 1, 0});
}

void test_parseFormat4_errors() {
  const std::vector<uint16_t> end{0xFFFF}, start{0xFFFF}, ro{0};
  const std::vector<int16_t> delta{1};

  {
    Bytes b = format4Bytes(end, start, delta, ro, {});
    TempFile f(b);
    auto in = f.open();
    CHECK_THROWS(readCmapFormat4(in, makeRecord("cmap", 0, 24),
                                 CmapEncodingRecord{3, 1, 25}),
                 "cmap format 4 offset is out of bounds");
  }

  Bytes wrongFormat = format4Bytes(end, start, delta, ro, {}, -1, 0, -1, 6);
  CHECK_THROWS(parseAt0(wrongFormat, 24), "cmap subtable is not format 4");

  Bytes zeroSegs = format4Bytes(end, start, delta, ro, {}, -1, 0, 0);
  CHECK_THROWS(parseAt0(zeroSegs, 24), "invalid cmap format 4 segment count");

  Bytes oddSegs = format4Bytes(end, start, delta, ro, {}, -1, 0, 3);
  CHECK_THROWS(parseAt0(oddSegs, 24), "invalid cmap format 4 segment count");

  Bytes tooShort = format4Bytes(end, start, delta, ro, {}, 22);
  CHECK_THROWS(parseAt0(tooShort, 24), "cmap format 4 subtable is too short");

  Bytes ok = format4Bytes(end, start, delta, ro, {});
  CHECK_THROWS(parseAt0(ok, 23), "cmap format 4 subtable exceeds cmap bounds");

  Bytes oddGlyphArray = format4Bytes(end, start, delta, ro, {}, 25);
  oddGlyphArray.u8(0);
  CHECK_THROWS(parseAt0(oddGlyphArray, 25),
               "invalid cmap format 4 glyph array length");

  Bytes badPad = format4Bytes(end, start, delta, ro, {}, -1, 1);
  CHECK_THROWS(parseAt0(badPad, 24), "invalid cmap format 4 reserved padding");

  Bytes truncated = format4Bytes(end, start, delta, ro, {});
  truncated.data.resize(20);
  CHECK_THROWS(parseAt0(truncated, 24), "failed to read u8");
}

// ---------------------------------------------------------------------------
// getGlyphId
// ---------------------------------------------------------------------------

void test_getGlyphId_contiguousSegment() {
  TempFile f{Bytes()};
  auto in = f.open();
  format4 t = sampleFormat4Struct();
  CHECK_EQ(getGlyphId(in, t, 'A'), 36);
  CHECK_EQ(getGlyphId(in, t, 'B'), 37);
  CHECK_EQ(getGlyphId(in, t, 'C'), 38);
}

void test_getGlyphId_glyphIdArraySegment() {
  TempFile f{Bytes()};
  auto in = f.open();
  format4 t = sampleFormat4Struct();
  CHECK_EQ(getGlyphId(in, t, 'a'), 105); // glyphIdArray[0] + idDelta
  CHECK_EQ(getGlyphId(in, t, 'b'), 0);   // 0 in glyphIdArray stays 0
}

void test_getGlyphId_unmapped() {
  TempFile f{Bytes()};
  auto in = f.open();
  format4 t = sampleFormat4Struct();
  CHECK_EQ(getGlyphId(in, t, 0x0000), 0);
  CHECK_EQ(getGlyphId(in, t, '@'), 0); // just below seg0
  CHECK_EQ(getGlyphId(in, t, 'D'), 0); // just above seg0
  CHECK_EQ(getGlyphId(in, t, 0x1234), 0);
  CHECK_EQ(getGlyphId(in, t, 0xFFFF), 0); // terminator: 0xFFFF + 1 wraps
}

void test_getGlyphId_deltaWrapsModulo65536() {
  TempFile f{Bytes()};
  auto in = f.open();
  format4 t;
  t.segCountX2 = 4;
  t.startCode = {0xF000, 0xFFFF};
  t.endCode = {0xF000, 0xFFFF};
  t.idDelta = {int16_t(0x1010), 1}; // 0xF000 + 0x1010 = 0x10010 -> 0x0010
  t.idRangeOffset = {0, 0};
  CHECK_EQ(getGlyphId(in, t, 0xF000), 0x0010);

  t.idDelta = {int16_t(0), 1};
  t.idRangeOffset = {4, 0}; // points at glyphIdArray[0]
  t.glyphIdArray = {0xFFFF};
  t.idDelta[0] = 2;         // 0xFFFF + 2 wraps to 1
  CHECK_EQ(getGlyphId(in, t, 0xF000), 1);
}

void test_getGlyphId_firstMatchingSegmentWins() {
  TempFile f{Bytes()};
  auto in = f.open();
  format4 t;
  t.segCountX2 = 4;
  t.startCode = {0x10, 0x10};
  t.endCode = {0x20, 0x20};
  t.idDelta = {1, 100};
  t.idRangeOffset = {0, 0};
  CHECK_EQ(getGlyphId(in, t, 0x15), 0x16);
}

void test_getGlyphId_errors() {
  TempFile f{Bytes()};
  auto in = f.open();

  format4 incomplete = sampleFormat4Struct();
  incomplete.idRangeOffset.pop_back();
  CHECK_THROWS(getGlyphId(in, incomplete, 'A'),
               "incomplete cmap format 4 segment arrays");

  format4 oddOffset = sampleFormat4Struct();
  oddOffset.idRangeOffset[1] = 5;
  CHECK_THROWS(getGlyphId(in, oddOffset, 'a'),
               "invalid cmap format 4 range offset");

  format4 pastEnd = sampleFormat4Struct();
  pastEnd.idRangeOffset[1] = 8; // 'a' -> glyphIdArray[2], size is 2
  CHECK_THROWS(getGlyphId(in, pastEnd, 'a'),
               "cmap format 4 glyph index is out of bounds");

  format4 beforeStart = sampleFormat4Struct();
  beforeStart.idRangeOffset[1] = 2; // 'a' -> glyphIdArray[-1]
  CHECK_THROWS(getGlyphId(in, beforeStart, 'a'),
               "cmap format 4 glyph index is out of bounds");
}

void test_getGlyphId_endToEndFromBytes() {
  Bytes b = sampleFormat4();
  TempFile f(b);
  auto in = f.open();
  format4 t = readCmapFormat4(in, makeRecord("cmap", 0, uint32_t(b.size())),
                              CmapEncodingRecord{3, 1, 0});
  CHECK_EQ(getGlyphId(in, t, 'A'), 36);
  CHECK_EQ(getGlyphId(in, t, 'a'), 105);
  CHECK_EQ(getGlyphId(in, t, 'z'), 0);
}

// ---------------------------------------------------------------------------
// Integration: IoskeleyMono-Regular.ttf and main()
// ---------------------------------------------------------------------------

const std::string kFontPath = std::string(REPO_ROOT) + "/IoskeleyMono-Regular.ttf";

void test_realFont() {
  std::ifstream in(kFontPath, std::ios::binary);
  CHECK(bool(in));
  if (!in) return;

  const uint64_t fileSize = std::filesystem::file_size(kFontPath);

  OffsetTable offset = readOffsetTable(in);
  CHECK_EQ(offset.sfntVersion, 0x00010000u);
  CHECK_EQ(offset.numTables, 18);

  auto tables = readTableDirectory(in, offset.numTables);
  CHECK_EQ(tables.size(), size_t(offset.numTables));
  for (const auto &[tag, record] : tables) {
    CHECK(uint64_t(record.offset) + record.length <= fileSize);
  }
  for (const char *tag : {"head", "maxp", "hhea", "cmap", "loca", "glyf",
                          "hmtx"}) {
    CHECK(tables.count(tag) == 1);
  }

  FontMetrics m = readMetrics(in, tables);
  CHECK_EQ(m.unitsPerEm, 1000);
  CHECK_EQ(m.indexToLocFormat, 1);
  CHECK_EQ(m.numGlyphs, 11588);
  CHECK(m.ascender > 0);
  CHECK(m.descender < 0);
  CHECK(m.numberOfHMetrics > 0 && m.numberOfHMetrics <= m.numGlyphs);

  // Independent consistency checks against table sizes.
  const TableRecord loca = requiredTable(tables, "loca");
  const uint32_t entrySize = m.indexToLocFormat == 0 ? 2 : 4;
  CHECK_EQ(loca.length, (uint32_t(m.numGlyphs) + 1) * entrySize);
  const TableRecord hmtx = requiredTable(tables, "hmtx");
  CHECK_EQ(hmtx.length,
           4u * m.numberOfHMetrics + 2u * (m.numGlyphs - m.numberOfHMetrics));

  auto locaOffsets = readLoca(in, loca, m);
  CHECK_EQ(locaOffsets.size(), size_t(m.numGlyphs) + 1);
  CHECK_EQ(locaOffsets.front(), 0u);
  CHECK(locaOffsets.back() <= requiredTable(tables, "glyf").length);

  const TableRecord cmap = requiredTable(tables, "cmap");
  auto records = readCmap(in, cmap);
  CHECK(!records.empty());
  CmapEncodingRecord rec = readCmapFormat4(in, cmap, records);
  CHECK_EQ(rec.platformID, 0);
  CHECK_EQ(rec.encodingID, 3);
  CHECK_EQ(rec.offset, 74u);

  format4 t = readCmapFormat4(in, cmap, rec);
  const size_t segCount = t.segCountX2 / 2;
  CHECK_EQ(t.endCode.size(), segCount);
  CHECK_EQ(t.endCode.back(), 0xFFFF); // spec-required terminator segment
  for (size_t i = 0; i < segCount; ++i) {
    CHECK(t.startCode[i] <= t.endCode[i]);
    if (i > 0) CHECK(t.endCode[i - 1] < t.startCode[i]);
  }

  CHECK_EQ(getGlyphId(in, t, 'A'), 36);
  CHECK_EQ(getGlyphId(in, t, 'B'), 37);
  // Every printable ASCII character should map to a real glyph.
  for (uint16_t cp = 0x20; cp < 0x7F; ++cp) {
    const uint16_t gid = getGlyphId(in, t, cp);
    CHECK(gid != 0 && gid < m.numGlyphs);
  }
}

void test_main() {
  const auto previousDir = std::filesystem::current_path();
  std::filesystem::current_path(REPO_ROOT); // main() opens the font by name

  std::ostringstream out;
  auto *previousBuf = std::cout.rdbuf(out.rdbuf());
  const int rc = main_under_test();
  std::cout.rdbuf(previousBuf);
  std::filesystem::current_path(previousDir);

  const std::string output = out.str();
  CHECK_EQ(rc, 0);
  CHECK(output.find("sfnt version: 0x00010000") != std::string::npos);
  CHECK(output.find("num tables: 18") != std::string::npos);
  CHECK(output.find("unitsPerEm: 1000") != std::string::npos);
  CHECK(output.find("numGlyphs: 11588") != std::string::npos);
  CHECK(output.find("glyph ID for 'A': 36") != std::string::npos);
}

void test_main_missingFont() {
  const auto previousDir = std::filesystem::current_path();
  std::filesystem::current_path(std::filesystem::temp_directory_path());

  std::ostringstream out, err;
  auto *previousOut = std::cout.rdbuf(out.rdbuf());
  auto *previousErr = std::cerr.rdbuf(err.rdbuf());
  const int rc = main_under_test();
  std::cout.rdbuf(previousOut);
  std::cerr.rdbuf(previousErr);
  std::filesystem::current_path(previousDir);

  CHECK_EQ(rc, 1);
  CHECK(err.str().find("error: ") == 0);
}

// ---------------------------------------------------------------------------

int main() {
  const std::vector<std::pair<const char *, std::function<void()>>> tests = {
      {"require", test_require},
      {"readU8", test_readU8},
      {"readU16BE", test_readU16BE},
      {"readI16BE", test_readI16BE},
      {"readU32BE", test_readU32BE},
      {"readTag", test_readTag},
      {"seekTo", test_seekTo},
      {"seekTo_failedStreamThrows", test_seekTo_failedStreamThrows},
      {"readOffsetTable", test_readOffsetTable},
      {"readOffsetTable_truncated", test_readOffsetTable_truncated},
      {"readTableDirectory", test_readTableDirectory},
      {"readTableDirectory_empty", test_readTableDirectory_empty},
      {"readTableDirectory_duplicateTagKeepsLast",
       test_readTableDirectory_duplicateTagKeepsLast},
      {"readTableDirectory_truncated", test_readTableDirectory_truncated},
      {"requiredTable", test_requiredTable},
      {"readMetrics", test_readMetrics},
      {"readMetrics_shortLocaFormat", test_readMetrics_shortLocaFormat},
      {"readMetrics_invalidIndexToLocFormat",
       test_readMetrics_invalidIndexToLocFormat},
      {"readMetrics_zeroHMetrics", test_readMetrics_zeroHMetrics},
      {"readMetrics_missingTables", test_readMetrics_missingTables},
      {"readMetrics_truncatedTable", test_readMetrics_truncatedTable},
      {"readLoca_shortFormatDoublesOffsets",
       test_readLoca_shortFormatDoublesOffsets},
      {"readLoca_longFormat", test_readLoca_longFormat},
      {"readLoca_zeroGlyphs", test_readLoca_zeroGlyphs},
      {"readLoca_unsorted", test_readLoca_unsorted},
      {"readLoca_truncated", test_readLoca_truncated},
      {"readCmap", test_readCmap},
      {"readCmap_noSubtables", test_readCmap_noSubtables},
      {"readCmap_truncated", test_readCmap_truncated},
      {"findFormat4Record_picksFirstFormat4",
       test_findFormat4Record_picksFirstFormat4},
      {"findFormat4Record_none", test_findFormat4Record_none},
      {"parseFormat4", test_parseFormat4},
      {"parseFormat4_noGlyphIdArray", test_parseFormat4_noGlyphIdArray},
      {"parseFormat4_errors", test_parseFormat4_errors},
      {"getGlyphId_contiguousSegment", test_getGlyphId_contiguousSegment},
      {"getGlyphId_glyphIdArraySegment", test_getGlyphId_glyphIdArraySegment},
      {"getGlyphId_unmapped", test_getGlyphId_unmapped},
      {"getGlyphId_deltaWrapsModulo65536",
       test_getGlyphId_deltaWrapsModulo65536},
      {"getGlyphId_firstMatchingSegmentWins",
       test_getGlyphId_firstMatchingSegmentWins},
      {"getGlyphId_errors", test_getGlyphId_errors},
      {"getGlyphId_endToEndFromBytes", test_getGlyphId_endToEndFromBytes},
      {"realFont", test_realFont},
      {"main", test_main},
      {"main_missingFont", test_main_missingFont},
  };

  int failedTests = 0;
  for (const auto &[name, fn] : tests) {
    const int before = g_failures;
    try {
      fn();
    } catch (const std::exception &e) {
      ++g_failures;
      std::cerr << "  FAIL unexpected exception: " << e.what() << "\n";
    }
    const bool ok = g_failures == before;
    if (!ok) ++failedTests;
    std::cout << (ok ? "[ OK ] " : "[FAIL] ") << name << "\n";
  }

  std::cout << "\n" << tests.size() - failedTests << "/" << tests.size()
            << " tests passed (" << g_checks << " checks, " << g_failures
            << " failures)\n";
  return g_failures == 0 ? 0 : 1;
}
