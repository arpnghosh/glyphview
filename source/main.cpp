#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <unordered_map>
#include <vector>

struct FontMetrics {
  uint16_t unitsPerEm = 0;
  int16_t indexToLocFormat = 0;
  uint16_t numGlyphs = 0;
  int16_t ascender = 0;
  int16_t descender = 0;
  int16_t lineGap = 0;
  uint16_t numberOfHMetrics = 0;
};

void require(bool condition, const std::string &message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

uint8_t readU8(std::ifstream &file) {
  char b = 0;
  file.read(&b, 1);
  require(bool(file), "failed to read u8");
  return static_cast<uint8_t>(b);
}

uint16_t readU16BE(std::ifstream &file) {
  uint8_t b0 = readU8(file);
  uint8_t b1 = readU8(file);
  return (uint16_t(b0) << 8) | uint16_t(b1);
}

int16_t readI16BE(std::ifstream &file) {
  return static_cast<int16_t>(readU16BE(file));
}

uint32_t readU32BE(std::ifstream &file) {
  uint8_t b0 = readU8(file);
  uint8_t b1 = readU8(file);
  uint8_t b2 = readU8(file);
  uint8_t b3 = readU8(file);
  return (uint32_t(b0) << 24) | (uint32_t(b1) << 16) | (uint32_t(b2) << 8) |
         uint32_t(b3);
}

std::string readTag(std::ifstream &file) {
  char tag[4];
  file.read(tag, 4);
  require(bool(file), "failed to read table tag");
  return std::string(tag, 4);
}

void skipTo(std::ifstream &file, uint32_t offset) {
  file.seekg(offset, std::ios::cur);
  require(bool(file), "failed to skip");
}

void seekTo(std::ifstream &file, uint32_t offset) {
  file.seekg(offset, std::ios::beg);
  require(bool(file), "failed to seek");
}

struct OffsetTable {
  uint32_t sfntVersion = 0;
  uint16_t numTables = 0;
  uint16_t searchRange = 0;
  uint16_t entrySelector = 0;
  uint16_t rangeShift = 0;
};

struct TableRecord {
  std::string tag;
  uint32_t checksum = 0;
  uint32_t offset = 0;
  uint32_t length = 0;
};

OffsetTable readOffsetTable(std::ifstream &file) {
  OffsetTable table;
  table.sfntVersion = readU32BE(file);
  table.numTables = readU16BE(file);
  table.searchRange = readU16BE(file);
  table.entrySelector = readU16BE(file);
  table.rangeShift = readU16BE(file);
  return table;
}

std::unordered_map<std::string, TableRecord>
readTableDirectory(std::ifstream &file, uint16_t numTables) {
  std::unordered_map<std::string, TableRecord> tables;
  for (uint16_t i = 0; i < numTables; i++) {
    TableRecord record;
    record.tag = readTag(file);
    record.checksum = readU32BE(file);
    record.offset = readU32BE(file);
    record.length = readU32BE(file);
    tables[record.tag] = record;
  }

  return tables;
}

const TableRecord &
requiredTable(const std::unordered_map<std::string, TableRecord> &tables,
              const std::string &tag) {
  auto it = tables.find(tag);
  require(it != tables.end(), "missing required table: " + tag);
  return it->second;
}

FontMetrics
readMetrics(std::ifstream &file,
            const std::unordered_map<std::string, TableRecord> &tables) {
  FontMetrics metrics;

  const TableRecord &head = requiredTable(tables, "head");
  seekTo(file, head.offset + 18);
  metrics.unitsPerEm = readU16BE(file);
  seekTo(file, head.offset + 50);
  metrics.indexToLocFormat = readI16BE(file);
  require(metrics.indexToLocFormat == 0 || metrics.indexToLocFormat == 1,
          "unsupported indexToLocFormat");

  const TableRecord &maxp = requiredTable(tables, "maxp");
  seekTo(file, maxp.offset + 4);
  metrics.numGlyphs = readU16BE(file);

  const TableRecord &hhea = requiredTable(tables, "hhea");
  seekTo(file, hhea.offset + 4);
  metrics.ascender = readI16BE(file);
  metrics.descender = readI16BE(file);
  metrics.lineGap = readI16BE(file);
  seekTo(file, hhea.offset + 34);
  metrics.numberOfHMetrics = readU16BE(file);
  require(metrics.numberOfHMetrics > 0, "invalid numberOfHMetrics");

  return metrics;
}

std::vector<uint32_t> readLoca(std::ifstream &file, const TableRecord &loca,
                               const FontMetrics &metrics) {
  std::vector<uint32_t> offsets;
  offsets.reserve(uint32_t(metrics.numGlyphs) + 1);

  seekTo(file, loca.offset);
  for (uint32_t i = 0; i < uint32_t(metrics.numGlyphs) + 1; i++) {
    if (metrics.indexToLocFormat == 0) {
      offsets.push_back(uint32_t(readU16BE(file)) * 2);
    } else {
      offsets.push_back(readU32BE(file));
    }
  }

  for (size_t i = 1; i < offsets.size(); i++) {
    require(offsets[i] >= offsets[i - 1], "loca offsets are not sorted");
  }

  return offsets;
}

std::vector<uint16_t> readHmtx(std::ifstream &file, const TableRecord &hmtx,
                               const FontMetrics &metrics) {
  require(metrics.numberOfHMetrics > 0 &&
              metrics.numberOfHMetrics <= metrics.numGlyphs,
          "invalid numberOfHMetrics");

  const uint32_t longMetricBytes = uint32_t(metrics.numberOfHMetrics) * 4;
  const uint32_t trailingLsbBytes =
      uint32_t(metrics.numGlyphs - metrics.numberOfHMetrics) * 2;
  require(hmtx.length >= longMetricBytes + trailingLsbBytes,
          "hmtx table is too short");

  std::vector<uint16_t> advanceWidths;
  advanceWidths.reserve(metrics.numGlyphs);

  seekTo(file, hmtx.offset);
  for (uint16_t i = 0; i < metrics.numberOfHMetrics; ++i) {
    advanceWidths.push_back(readU16BE(file));
    readI16BE(file);
  }

  const uint16_t lastAdvance = advanceWidths.back();
  for (uint16_t i = metrics.numberOfHMetrics; i < metrics.numGlyphs; ++i) {
    advanceWidths.push_back(lastAdvance);
    readI16BE(file);
  }

  return advanceWidths;
}

struct CmapEncodingRecord {
  uint16_t platformID;
  uint16_t encodingID;
  uint32_t offset;
};

// struct cmap {
//   uint16_t version;
//   uint16_t numTables;
//   std::vector<CmapEncodingRecord> CmapEncodingRecords;
// };

std::vector<CmapEncodingRecord> readCmap(std::ifstream &file,
                                         const TableRecord &cmap) {

  std::vector<CmapEncodingRecord> CmapEncodingRecords;

  file.seekg(cmap.offset);

  uint16_t version = readU16BE(file);
  uint16_t numTables = readU16BE(file);

  for (uint16_t i = 0; i < numTables; i++) {
    uint16_t platformID = readU16BE(file);
    uint16_t encodingID = readU16BE(file);
    uint32_t offset = readU32BE(file);

    // auto returnPos = file.tellg();

    CmapEncodingRecords.push_back({platformID, encodingID, offset});

    // seekTo(file, cmap.offset + offset);
    //
    // uint16_t format = readU16BE(file);
    //
    // if (format == 4) {
    //   std::cout << format << std::endl;
    //   file.seekg(returnPos);
    //   return {platformID, encodingID, offset};
    // }
    //
    // std::cout << format << std::endl;

    // file.seekg(returnPos);
  }
  return CmapEncodingRecords;
}

CmapEncodingRecord readCmapFormat4(std::ifstream &file, const TableRecord &cmap,
                                   std::vector<CmapEncodingRecord> &records) {
  for (const auto &record : records) {
    seekTo(file, cmap.offset + record.offset);

    uint16_t format = readU16BE(file);

    if (format == 4) {
      return record;
    }
  }
  throw std::runtime_error("no cmap format 4 subtable found");
}

struct format4 {
  uint16_t format = 4;
  uint16_t length = 0;
  uint16_t language = 0;
  uint16_t segCountX2 = 0;
  uint16_t searchRange = 0;
  uint16_t entrySelector = 0;
  uint16_t rangeShift = 0;
  std::vector<uint16_t> endCode;
  uint16_t reservedPad = 0;
  std::vector<uint16_t> startCode;
  std::vector<int16_t> idDelta;
  std::vector<uint16_t> idRangeOffset;
  std::vector<uint16_t> glyphIdArray;
};

format4 readCmapFormat4(std::ifstream &file, const TableRecord &cmap,
                        const CmapEncodingRecord &record) {
  require(record.offset <= cmap.length,
          "cmap format 4 offset is out of bounds");
  seekTo(file, cmap.offset + record.offset);

  format4 subtable;
  subtable.format = readU16BE(file);
  require(subtable.format == 4, "cmap subtable is not format 4");

  subtable.length = readU16BE(file);
  subtable.language = readU16BE(file);
  subtable.segCountX2 = readU16BE(file);
  subtable.searchRange = readU16BE(file);
  subtable.entrySelector = readU16BE(file);
  subtable.rangeShift = readU16BE(file);

  require(subtable.segCountX2 != 0 && subtable.segCountX2 % 2 == 0,
          "invalid cmap format 4 segment count");

  const uint32_t segmentCount = subtable.segCountX2 / 2;
  const uint32_t minimumLength = 16 + 8 * segmentCount;
  require(subtable.length >= minimumLength,
          "cmap format 4 subtable is too short");
  require(subtable.length <= cmap.length - record.offset,
          "cmap format 4 subtable exceeds cmap bounds");
  require((subtable.length - minimumLength) % 2 == 0,
          "invalid cmap format 4 glyph array length");

  subtable.endCode.reserve(segmentCount);
  subtable.startCode.reserve(segmentCount);
  subtable.idDelta.reserve(segmentCount);
  subtable.idRangeOffset.reserve(segmentCount);

  for (uint32_t i = 0; i < segmentCount; ++i) {
    subtable.endCode.push_back(readU16BE(file));
  }

  subtable.reservedPad = readU16BE(file);
  require(subtable.reservedPad == 0, "invalid cmap format 4 reserved padding");

  for (uint32_t i = 0; i < segmentCount; ++i) {
    subtable.startCode.push_back(readU16BE(file));
  }
  for (uint32_t i = 0; i < segmentCount; ++i) {
    subtable.idDelta.push_back(readI16BE(file));
  }
  for (uint32_t i = 0; i < segmentCount; ++i) {
    subtable.idRangeOffset.push_back(readU16BE(file));
  }

  const uint32_t glyphCount = (subtable.length - minimumLength) / 2;
  subtable.glyphIdArray.reserve(glyphCount);
  for (uint32_t i = 0; i < glyphCount; ++i) {
    subtable.glyphIdArray.push_back(readU16BE(file));
  }

  return subtable;
}

uint16_t getGlyphId(std::ifstream &, const format4 &table, uint16_t codepoint) {
  const uint16_t segCount = table.segCountX2 / 2;
  require(table.startCode.size() >= segCount &&
              table.endCode.size() >= segCount &&
              table.idDelta.size() >= segCount &&
              table.idRangeOffset.size() >= segCount,
          "incomplete cmap format 4 segment arrays");

  for (uint16_t i = 0; i < segCount; i++) {
    if (codepoint < table.startCode[i])
      continue;
    if (codepoint > table.endCode[i])
      continue;

    // For contiguous range of characters
    if (table.idRangeOffset[i] == 0) {
      return static_cast<uint16_t>(codepoint + table.idDelta[i]);
    }

    require(table.idRangeOffset[i] % 2 == 0,
            "invalid cmap format 4 range offset");

    // idRangeOffset is measured in bytes from its own array element. Convert
    // that address to an index relative to the start of glyphIdArray.
    const int32_t glyphIndex = static_cast<int32_t>(i) - segCount +
                               table.idRangeOffset[i] / 2 +
                               (codepoint - table.startCode[i]);
    require(glyphIndex >= 0 &&
                static_cast<size_t>(glyphIndex) < table.glyphIdArray.size(),
            "cmap format 4 glyph index is out of bounds");

    const uint16_t glyphId = table.glyphIdArray[glyphIndex];
    if (glyphId == 0) {
      return 0;
    }
    return static_cast<uint16_t>(glyphId + table.idDelta[i]);
  }

  return 0;
}

struct glyphRange {
  int32_t offset;
  int32_t length;
};

glyphRange glyphRangeForId(const std::vector<uint32_t> &offsets,
                           const uint16_t glyphId) {
  require(size_t(glyphId) + 1 < offsets.size(),
          "glyph id is out of loca range");

  glyphRange data;

  data.offset = offsets[glyphId];
  data.length = offsets[glyphId + 1] - offsets[glyphId];

  return data;
}

// parsing the glyph table
struct glyphHeaderData {
  int16_t numOfContours;
  int16_t xMin;
  int16_t yMin;
  int16_t xMax;
  int16_t yMax;
};

struct simpleGlyph {
  glyphHeaderData header;
  std::vector<int16_t> endPtsOfContours;
  uint16_t instructionLength;
  std::vector<int8_t> instructions;
  std::vector<int8_t> flags;
  std::vector<int> xCoordinates;
  std::vector<int> yCoordinates;
};

bool isFlagIndexSet(uint8_t flag, uint8_t index) { return (flag >> index) & 1; }

std::vector<int> readCoordinates(std::ifstream &file,
                                 const std::vector<int8_t> &flags,
                                 bool isXcoord) {
  uint8_t shortVectorBit = isXcoord ? 1 : 2;
  uint8_t signSkipVectorBit = isXcoord ? 4 : 5;

  std::vector<int> coordinates;
  coordinates.reserve(flags.size());

  for (size_t i = 0; i < flags.size(); i++) {
    uint8_t flag = static_cast<uint8_t>(flags[i]);
    bool isShort = isFlagIndexSet(flag, shortVectorBit);

    int prevCoord = coordinates.empty() ? 0 : coordinates.back();
    int offset = 0;

    if (isShort) {
      int byteOffset = readU8(file);
      int sign = isFlagIndexSet(flag, signSkipVectorBit) ? 1 : -1;
      offset = sign * byteOffset;
    } else if (!isFlagIndexSet(flag, signSkipVectorBit)) {
      int16_t wordOffset = static_cast<int16_t>(readU16BE(file));
      offset = wordOffset;
    }

    coordinates.push_back(prevCoord + offset);
  }
  return coordinates;
}

// struct compoundGlyph {};
simpleGlyph parseGlyphData(std::ifstream &file, const glyphRange &range,
                           const TableRecord &glyph) {

  simpleGlyph g{};
  if (range.length == 0)
    return g;

  glyphHeaderData d;
  seekTo(file, glyph.offset + range.offset);

  d.numOfContours = readU16BE(file);
  d.xMin = readI16BE(file);
  d.yMin = readI16BE(file);
  d.xMax = readI16BE(file);
  d.yMax = readI16BE(file);

  if (d.numOfContours < 0) {
    g.header = d;
    return g;
  }

  uint16_t numPoints = 0;

  g.header = d;
  g.endPtsOfContours.resize(d.numOfContours);

  for (uint16_t i = 0; i < d.numOfContours; i++) {
    uint16_t contourEndIndex = readU16BE(file);
    numPoints = std::max(numPoints, static_cast<uint16_t>(contourEndIndex + 1));
    g.endPtsOfContours[i] = contourEndIndex;
  }

  g.instructionLength = readU16BE(file);
  skipTo(file, g.instructionLength); // skip the instructionLength

  g.flags.reserve(numPoints);

  // Flag expansion algorithm
  while (g.flags.size() < numPoints) {
    uint8_t flag = readU8(file);
    g.flags.push_back(flag);

    if (isFlagIndexSet(flag, 3)) {        // REPEAT_FLAG
      uint8_t repeatCount = readU8(file); // number of *additional* copies
      for (uint8_t i = 0; i < repeatCount; ++i)
        g.flags.push_back(flag);
    }
  }
  g.xCoordinates = readCoordinates(file, g.flags, true);
  g.yCoordinates = readCoordinates(file, g.flags, false);

  return g;
}

struct Pt {
  float x, y;
  bool on; // outline passes through the point or not
};

struct Quad {
  Pt p0, c, p1;
};

// struct Segment {
//   bool isCurve;
//   Pt p0, c, p1;
// };

// using Contour = std::vector<Segment>;

std::vector<std::vector<Pt>> splitContour(const simpleGlyph &g) {
  std::vector<std::vector<Pt>> out;
  size_t start = 0;
  for (int16_t e : g.endPtsOfContours) {
    size_t end = uint16_t(e);
    std::vector<Pt> c;
    for (size_t i = start; i <= end; i++) {
      c.push_back({float(g.xCoordinates[i]), float(g.yCoordinates[i]),
                   isFlagIndexSet(g.flags[i], 0)});
    }
    out.push_back(c);
    start = end + 1;
  }
  return out;
}

std::vector<Pt> rotatePts(std::vector<Pt> in) {
  if (in.empty()) {
    return in;
  }
  for (size_t i = 0; i < in.size(); i++) {
    if (in[i].on) {
      std::rotate(in.begin(), in.begin() + i, in.end());
      return in;
    }
  }

  Pt mp;
  mp.on = true;
  mp.x = (in[0].x + in[in.size() - 1].x) / 2.0f;
  mp.y = (in[0].y + in[in.size() - 1].y) / 2.0f;
  in.insert(in.begin(), mp);

  return in;
}

std::vector<Quad> buildContours(std::vector<std::vector<Pt>> Pts) {

  require(Pts.empty(), "skip empty contours");

  std::vector<Quad> quads;

  for (size_t i = 0; i < Pts.size(); i++) {

    std::vector<Pt> pts = rotatePts(Pts[i]);
    pts.push_back(pts[0]);

    int j = 1;
    int n = pts.size();
    Pt cur = pts[0];

    while (j < n) {
      if (pts[j].on) {
        // current --- next : Line Segment
        Quad q;
        // s.isCurve = false;
        q.p0 = cur;
        q.p1 = pts[j];
        q.c = {(q.p0.x + q.p1.x) * 0.5f, (q.p0.y + q.p1.y) * 0.5f, false};
        quads.push_back(q);
        cur = pts[j];
        j++;
      } else {
        // on -- off -- on
        if (pts[j + 1].on) {
          Quad q;
          // s.isCurve = true;
          q.p0 = cur;
          q.c = pts[j];
          q.p1 = pts[j + 1];
          quads.push_back(q);

          cur = pts[j + 1];
          j += 2;
        }
        // on -- off -- off
        else if (!pts[j + 1].on) {
          Pt m;
          m.x = (pts[j].x + pts[j + 1].x) / 2.0f;
          m.y = (pts[j].y + pts[j + 1].y) / 2.0f;
          m.on = true;

          Quad q;
          // s.isCurve = true;
          q.p0 = cur;
          q.c = pts[j];
          q.p1 = m;
          quads.push_back(q);

          cur = m;
          j++;
        }
      }
    }
  }
  return quads;
}

struct Band {
  std::vector<int> byMaxDesc; // for positive-direction rays
  std::vector<int> byMinAsc;  // for negative-direction rays
};

struct BandSet {
  std::vector<Band> bands;
  float lo = 0.0f;
  float invWidth = 1.0f;
  int n = 1;

  // Band index of a coordinate
  int indexOf(float v) const {
    int i = (int)std::floor((v - lo) * invWidth);
    return std::clamp(i, 0, n - 1);
  }
};

BandSet buildBands(const std::vector<Quad> &q, bool horizontal,
                   float pad = 0.0f) {

  float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
  for (const Quad &qd : q) {
    for (const Pt *p : {&qd.p0, &qd.c, &qd.p1}) {
      minX = std::min(minX, p->x);
      maxX = std::max(maxX, p->x);
      minY = std::min(minY, p->y);
      maxY = std::max(maxY, p->y);
    }
  }

  float lo = horizontal ? minY : minX;
  float hi = horizontal ? maxY : maxX;

  if (q.empty() || !(hi > lo)) {
    lo = q.empty() ? 0.0f : lo;
    hi = lo + 1.0f;
  }

  int nBands = std::clamp((int)q.size() / 4 + 1, 1, 16);

  BandSet set;
  set.n = nBands;
  set.lo = lo;
  set.invWidth = nBands / (hi - lo);
  set.bands.resize(nBands);

  auto across = [&](const Pt &p) { return horizontal ? p.y : p.x; };
  auto along = [&](const Pt &p) { return horizontal ? p.x : p.y; };

  std::vector<float> maxAlong(q.size()), minAlong(q.size());

  for (int i = 0; i < (int)q.size(); i++) {
    float a0 = std::min({across(q[i].p0), across(q[i].c), across(q[i].p1)});
    float a1 = std::max({across(q[i].p0), across(q[i].c), across(q[i].p1)});
    minAlong[i] = std::min({along(q[i].p0), along(q[i].c), along(q[i].p1)});
    maxAlong[i] = std::max({along(q[i].p0), along(q[i].c), along(q[i].p1)});

    if (a0 == a1)
      continue; // parallel to the ray: never contributes

    // int first = std::clamp((int)std::floor((a0 - pad - lo) / w), 0, nBands -
    // 1); int last = std::clamp((int)std::floor((a1 + pad - lo) / w), 0, nBands
    // - 1);
    int first = set.indexOf(a0 - pad);
    int last = set.indexOf(a1 + pad);
    for (int b = first; b <= last; b++) {
      set.bands[b].byMaxDesc.push_back(i);
      set.bands[b].byMinAsc.push_back(i);
    }
  }
  for (auto &b : set.bands) {
    std::sort(b.byMaxDesc.begin(), b.byMaxDesc.end(),
              [&](int a, int c) { return maxAlong[a] > maxAlong[c]; });
    std::sort(b.byMinAsc.begin(), b.byMinAsc.end(),
              [&](int a, int c) { return minAlong[a] < minAlong[c]; });
  }
  return set;
}

struct Roots {
  float t1, t2;
  bool valid;
};

float sat(float x) { return std::fmin(std::fmax(x, 0.0f), 1.0f); }

Roots solveQuadratic(float y0, float y1, float y2) {
  float a = y0 - 2.0f * y1 + y2;
  float b = y0 - y1;
  float c = y0;

  if (a == 0.0f) {
    if (b == 0.0f)
      return {0.0f, 0.0f, false};

    float t = c / (2.0f * b);
    return {t, t, true};
  }

  float disc = b * b - a * c;

  if (disc < 0.0f)
    return {b / a, b / a, true};

  float s = std::sqrt(disc);
  if (b > 0.0f)
    return {c / (b + s), (b + s) / a, true};
  if (b < 0.0f)
    return {(b - s) / a, c / (b - s), true};
  return {-s / a, s / a, true};
}

uint32_t rootCode(float y0, float y1, float y2) {
  return ((y0 > 0.0f) ? 2u : 0u) | ((y1 > 0.0f) ? 4u : 0u) |
         ((y2 > 0.0f) ? 8u : 0u);
}

uint32_t eligibleRoots(float y0, float y1, float y2) {
  return 0x2E74u >> rootCode(y0, y1, y2) & 3u;
}

struct RayResult {
  float cov = 0.0f;
  float weight = 0.0f;
};

struct Vec2 {
  float x, y;
};

struct Curve {
  Vec2 p0, p1, p2;
};

RayResult castRay(const Curve *curves, size_t n, Vec2 o, float m,
                  bool vertical) {
  RayResult r;
  for (size_t i = 0; i < n; ++i) {
    const Curve &c = curves[i];
    float u0, u1, u2, v0, v1, v2; // u: along the ray, v: across it
    if (!vertical) {
      u0 = c.p0.x - o.x;
      u1 = c.p1.x - o.x;
      u2 = c.p2.x - o.x;
      v0 = c.p0.y - o.y;
      v1 = c.p1.y - o.y;
      v2 = c.p2.y - o.y;
    } else {
      u0 = c.p0.y - o.y;
      u1 = c.p1.y - o.y;
      u2 = c.p2.y - o.y;
      v0 = c.p0.x - o.x;
      v1 = c.p1.x - o.x;
      v2 = c.p2.x - o.x;
    }

    uint32_t code = eligibleRoots(v0, v1, v2);
    if (!code)
      continue;

    Roots t = solveQuadratic(v0, v1, v2);
    if (code == 3u && t.t1 == t.t2)
      continue;

    auto U = [&](float tt) {
      float s = 1.0f - tt;
      return s * s * u0 + 2.0f * s * tt * u1 + tt * tt * u2;
    };

    if (code & 1u) {
      float x = m * U(t.t1);
      r.cov += sat(x + 0.5f);
      r.weight = std::fmax(r.weight, sat(1.0f - std::fabs(x) * 2.0f));
    }
    if (code & 2u) {
      float x = m * U(t.t2);
      r.cov -= sat(x + 0.5f);
      r.weight = std::fmax(r.weight, sat(1.0f - std::fabs(x) * 2.0f));
    }
  }
  if (vertical)
    r.cov = -r.cov; // swapping x/y is a reflection, which flips winding
  return r;
}

inline float coverage(const Curve *curves, size_t n, Vec2 o, float m) {
  RayResult h = castRay(curves, n, o, m, false);
  RayResult v = castRay(curves, n, o, m, true);
  float w = std::fmax(h.weight + v.weight, 1.0f / 65536.0f);
  float weighted = std::fabs(h.cov * h.weight + v.cov * v.weight) / w;
  float fallback = std::fmin(std::fabs(h.cov), std::fabs(v.cov));
  return sat(std::fmax(weighted, fallback));
}

struct GlyphData {
  std::vector<Quad> quads; // em space
  BandSet hBands;          // horizontal strips (used by horizontal rays)
  BandSet vBands;          // vertical strips   (used by vertical rays)
  std::vector<int> all;    // 0..N-1, the "no bands" candidate list
};

GlyphData prepareGlyph(const std::vector<Quad> &fontUnitQuads,
                       float unitsPerEm) {
  GlyphData g;
  g.quads = fontUnitQuads;
  const float s = 1.0f / unitsPerEm;
  for (Quad &c : g.quads) {
    for (Pt *p : {&c.p0, &c.c, &c.p1}) {
      p->x *= s;
      p->y *= s;
    }
  }
  g.hBands = buildBands(g.quads, true);
  g.vBands = buildBands(g.quads, false);
  g.all.resize(g.quads.size());
  for (size_t i = 0; i < g.all.size(); i++)
    g.all[i] = (int)i;
  return g;
}

// constexpr int WIDTH = 800;
// constexpr int HEIGHT = 800;

// constexpr float SCALE = 0.5f;
// constexpr float OFFSET_X = 100.0f;
// constexpr float BASELINE_Y = 650.0f;

// void drawPoints(SDL_Renderer *renderer,
//                 const std::vector<std::vector<Pt>> &contours) {
//   for (const auto &contour : contours) {
//     for (const Pt &p : contour) {
//       int x = static_cast<int>(OFFSET_X + p.x * SCALE);
//       int y = static_cast<int>(BASELINE_Y - p.y * SCALE);

//       if (p.on) {
//         // On-curve points: blue
//         SDL_SetRenderDrawColor(renderer, 0, 0, 255, 255);
//       } else {
//         // Off-curve control points: red
//         SDL_SetRenderDrawColor(renderer, 255, 0, 0, 255);
//       }

//       SDL_RenderDrawPoint(renderer, x, y);
//     }
//   }
// }

int main() {
  try {
    std::ifstream file("../fonts/IoskeleyMono.ttf", std::ios::binary);
    require(bool(file), "failed to find the font file");

    OffsetTable offset = readOffsetTable(file);

    std::cout << "sfnt version: 0x" << std::hex << std::setw(8)
              << std::setfill('0') << offset.sfntVersion << std::dec << "\n";
    std::cout << "num tables: " << offset.numTables << "\n";

    auto tables = readTableDirectory(file, offset.numTables);

    for (const auto &[tag, record] : tables) {
      std::cout << "tag=" << tag << " offset=" << record.offset
                << " length=" << record.length
                << " checksum=" << record.checksum << "\n";
    }

    FontMetrics metrics = readMetrics(file, tables);
    std::cout << "unitsPerEm: " << metrics.unitsPerEm << "\n";
    std::cout << "indexToLocFormat: " << metrics.indexToLocFormat << "\n";
    std::cout << "numGlyphs: " << metrics.numGlyphs << "\n";

    const std::vector<uint32_t> locaOffsets =
        readLoca(file, requiredTable(tables, "loca"), metrics);
    const std::vector<uint16_t> advanceWidths =
        readHmtx(file, requiredTable(tables, "hmtx"), metrics);

    std::vector<CmapEncodingRecord> cmapEncodingRecords =
        readCmap(file, requiredTable(tables, "cmap"));

    CmapEncodingRecord cmapFormat4 = readCmapFormat4(
        file, requiredTable(tables, "cmap"), cmapEncodingRecords);

    std::cout << "offset :" << cmapFormat4.offset << std::endl
              << "encodingID :" << cmapFormat4.encodingID << std::endl
              << "platformID:" << cmapFormat4.platformID << std::endl;

    format4 format4Table =
        readCmapFormat4(file, requiredTable(tables, "cmap"), cmapFormat4);
    const uint16_t sampleCodepoint = static_cast<uint16_t>('B');
    const uint16_t sampleGlyphId =
        getGlyphId(file, format4Table, sampleCodepoint);
    std::cout << "glyph ID for 'A': " << sampleGlyphId << "\n";

    glyphRange glyphRangeData = glyphRangeForId(locaOffsets, sampleGlyphId);
    std::cout << "glyph offset: " << glyphRangeData.offset << "\n";
    std::cout << "glyph length: " << glyphRangeData.length << "\n";
    std::cout << "advance width: " << advanceWidths[sampleGlyphId] << "\n";

    simpleGlyph gd =
        parseGlyphData(file, glyphRangeData, requiredTable(tables, "glyf"));

    // Output glyph header
    std::cout << "Glyph header:\n";
    std::cout << "  numOfContours: " << gd.header.numOfContours << "\n";
    std::cout << "  xMin: " << gd.header.xMin << "\n";
    std::cout << "  yMin: " << gd.header.yMin << "\n";
    std::cout << "  xMax: " << gd.header.xMax << "\n";
    std::cout << "  yMax: " << gd.header.yMax << "\n";

    // Check header abnormalities
    if (gd.header.numOfContours == 0) {
      std::cerr << "Warning: glyph has 0 contours\n";
    }
    if (gd.header.xMin >= gd.header.xMax) {
      std::cerr << "Warning: invalid xMin >= xMax\n";
    }
    if (gd.header.yMin >= gd.header.yMax) {
      std::cerr << "Warning: invalid yMin >= yMax\n";
    }

    // Output contour end points
    std::cout << "Contour end points (" << gd.endPtsOfContours.size() << "):\n";
    for (size_t i = 0; i < gd.endPtsOfContours.size(); i++) {
      std::cout << "  [" << i << "]: " << gd.endPtsOfContours[i] << "\n";
    }
    if (gd.endPtsOfContours.empty()) {
      std::cerr << "Warning: no contour end points\n";
    }

    // Output flags
    std::cout << "Flags (" << gd.flags.size() << "):\n";
    for (size_t i = 0; i < gd.flags.size(); i++) {
      std::cout << "  [" << i << "]: 0x" << std::hex << (int)gd.flags[i]
                << std::dec << "\n";
    }
    if (gd.flags.empty()) {
      std::cerr << "Warning: no flags\n";
    }

    // Output x coordinates
    std::cout << "X coordinates (" << gd.xCoordinates.size() << "):";
    for (size_t i = 0; i < gd.xCoordinates.size(); i++) {
      std::cout << " " << gd.xCoordinates[i];
    }
    std::cout << "\n";
    if (gd.xCoordinates.empty()) {
      std::cerr << "Warning: no x coordinates\n";
    }

    // Output y coordinates
    std::cout << "Y coordinates (" << gd.yCoordinates.size() << "):";
    for (size_t i = 0; i < gd.yCoordinates.size(); i++) {
      std::cout << " " << gd.yCoordinates[i];
    }
    std::cout << "\n";
    if (gd.yCoordinates.empty()) {
      std::cerr << "Warning: no y coordinates\n";
    }

    std::vector<Quad> quads = buildContours(splitContour(gd));

    // TODO: DO somethings with bandSet data
    // std::vector<Band> Hbands = buildBands(quads, true);
    // std::vector<Band> Vbands = buildBands(quads, false);
    //

    // if (SDL_Init(SDL_INIT_VIDEO) != 0) {
    //   std::cerr << SDL_GetError() << '\n';
    //   return 1;
    // }

    // SDL_Window *window = SDL_CreateWindow(
    //     "TTF Point Viewer", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
    //     WIDTH, HEIGHT, SDL_WINDOW_SHOWN);

    // if (!window) {
    //   std::cerr << SDL_GetError() << '\n';
    //   SDL_Quit();
    //   return 1;
    // }

    // // Force CPU software rendering.
    // SDL_Renderer *renderer =
    //     SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);

    // if (!renderer) {
    //   std::cerr << SDL_GetError() << '\n';
    //   SDL_DestroyWindow(window);
    //   SDL_Quit();
    //   return 1;
    // }

    // std::vector<std::vector<Pt>> contours = splitContour(gd);

    // TEST ////////////////////////////////////////
    // std::vector<std::vector<Pt>> example_contour = {{
    //                                                     {10, 88, true},
    //                                                     {20, 70, true},
    //                                                 },
    //                                                 {

    //                                                     {40, 90, false},
    //                                                     {50, 80, false},
    //                                                     {10, 88, true},
    //                                                     {20, 70, true},
    //                                                 }};

    // std::vector<Contour> out = tbd(example_contour);
    // for (const auto &c : out) {
    //   std::cout << "contour\n";
    //   for (const auto &s : c) {
    //     std::cout << s.isCurve;
    //     std::cout << std::endl;
    //   }
    // }
    /////////////////////////////////////////////////

    //   bool running = true;
    //   SDL_Event event;

    //   while (running) {
    //     while (SDL_PollEvent(&event)) {
    //       if (event.type == SDL_QUIT) {
    //         running = false;
    //       }
    //     }
    //     SDL_SetRenderDrawColor(renderer, 17, 17, 27, 255);
    //     SDL_RenderClear(renderer);

    //     drawPoints(renderer, contours);

    //     SDL_RenderPresent(renderer);
    //   }

    //   SDL_DestroyRenderer(renderer);
    //   SDL_DestroyWindow(window);
    //   SDL_Quit();

  } catch (const std::exception &e) {
    std::cerr << "error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
