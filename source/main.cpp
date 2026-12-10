#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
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

  // TODO: Compound Glyphs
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
  if (Pts.empty()) {
    return {};
  }

  std::vector<Quad> quads;

  for (size_t i = 0; i < Pts.size(); i++) {
    if (Pts[i].empty()) {
      continue;
    }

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

/* Band optimization (disabled for now)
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
*/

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
  std::vector<Curve> curves; // em space
  float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
  float advance = 0.0f;
  // Band optimization (disabled for now):
  // BandSet hBands;
  // BandSet vBands;
  // std::vector<int> all;
};

GlyphData prepareGlyph(const std::vector<Quad> &fontUnitQuads, float unitsPerEm,
                       float advanceEm) {
  GlyphData g;
  g.advance = advanceEm;
  g.curves.reserve(fontUnitQuads.size());

  const float s = 1.0f / unitsPerEm;
  float minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;

  for (const Quad &q : fontUnitQuads) {
    Curve c;
    c.p0 = {q.p0.x * s, q.p0.y * s};
    c.p1 = {q.c.x * s, q.c.y * s};
    c.p2 = {q.p1.x * s, q.p1.y * s};
    g.curves.push_back(c);

    for (const Vec2 &p : {c.p0, c.p1, c.p2}) {
      minX = std::fmin(minX, p.x);
      maxX = std::fmax(maxX, p.x);
      minY = std::fmin(minY, p.y);
      maxY = std::fmax(maxY, p.y);
    }
  }

  if (!g.curves.empty()) {
    g.minX = minX;
    g.minY = minY;
    g.maxX = maxX;
    g.maxY = maxY;
  }

  // Band optimization (disabled for now):
  // g.hBands = buildBands(emQuads, true);
  // g.vBands = buildBands(emQuads, false);
  // g.all.resize(g.curves.size());
  // for (size_t i = 0; i < g.all.size(); i++)
  //   g.all[i] = (int)i;
  return g;
}

std::vector<uint32_t> decodeUtf8(const std::string &s) {
  std::vector<uint32_t> out;
  size_t i = 0;
  while (i < s.size()) {
    uint8_t b0 = static_cast<uint8_t>(s[i]);
    if (b0 < 0x80) {
      out.push_back(b0);
      i += 1;
    } else if ((b0 & 0xE0) == 0xC0 && i + 1 < s.size()) {
      uint32_t cp =
          ((b0 & 0x1Fu) << 6) | (static_cast<uint8_t>(s[i + 1]) & 0x3Fu);
      out.push_back(cp);
      i += 2;
    } else if ((b0 & 0xF0) == 0xE0 && i + 2 < s.size()) {
      uint32_t cp = ((b0 & 0x0Fu) << 12) |
                    ((static_cast<uint8_t>(s[i + 1]) & 0x3Fu) << 6) |
                    (static_cast<uint8_t>(s[i + 2]) & 0x3Fu);
      out.push_back(cp);
      i += 3;
    } else if ((b0 & 0xF8) == 0xF0 && i + 3 < s.size()) {
      uint32_t cp = ((b0 & 0x07u) << 18) |
                    ((static_cast<uint8_t>(s[i + 1]) & 0x3Fu) << 12) |
                    ((static_cast<uint8_t>(s[i + 2]) & 0x3Fu) << 6) |
                    (static_cast<uint8_t>(s[i + 3]) & 0x3Fu);
      out.push_back(cp);
      i += 4;
    } else {
      i += 1;
    }
  }
  return out;
}

void popUtf8Char(std::string &s) {
  while (!s.empty()) {
    uint8_t back = static_cast<uint8_t>(s.back());
    s.pop_back();
    if ((back & 0xC0) != 0x80) {
      break;
    }
  }
}

struct FontContext {
  std::ifstream file;
  FontMetrics metrics;
  TableRecord glyfTable;
  std::vector<uint32_t> locaOffsets;
  std::vector<uint16_t> advanceWidths;
  format4 cmap4;
  std::unordered_map<uint16_t, GlyphData> cache;

  const GlyphData &getGlyph(uint32_t codepoint) {
    uint16_t cp =
        (codepoint <= 0xFFFFu) ? static_cast<uint16_t>(codepoint) : 0u;
    auto it = cache.find(cp);
    if (it != cache.end()) {
      return it->second;
    }

    uint16_t glyphId = getGlyphId(file, cmap4, cp);
    glyphRange range = glyphRangeForId(locaOffsets, glyphId);
    simpleGlyph gd = parseGlyphData(file, range, glyfTable);
    std::vector<Quad> quads = buildContours(splitContour(gd));
    float adv = float(advanceWidths[glyphId]) / float(metrics.unitsPerEm);
    GlyphData data = prepareGlyph(quads, float(metrics.unitsPerEm), adv);

    auto [inserted, _] = cache.emplace(cp, std::move(data));
    return inserted->second;
  }
};

void renderTextToRGBA(FontContext &font, const std::string &text, int width,
                      int height, float panX, float panY, float zoom,
                      float lineHeight, std::vector<float> &covBuf,
                      std::vector<uint8_t> &rgba) {
  const size_t pixelCount =
      static_cast<size_t>(width) * static_cast<size_t>(height);
  covBuf.assign(pixelCount, 0.0f);
  rgba.resize(pixelCount * 4);

  const float spaceAdv = font.getGlyph(' ').advance;
  const std::vector<uint32_t> codepoints = decodeUtf8(text);

  float penX = 0.0f;
  float penY = 0.0f;

  for (uint32_t cp : codepoints) {
    if (cp == '\n') {
      penX = 0.0f;
      penY -= lineHeight;
      continue;
    }
    if (cp == '\t') {
      penX += spaceAdv * 4.0f;
      continue;
    }

    const GlyphData &g = font.getGlyph(cp);
    if (!g.curves.empty()) {
      float sx0 = panX + (penX + g.minX) * zoom - 1.0f;
      float sx1 = panX + (penX + g.maxX) * zoom + 1.0f;
      float sy0 = panY - (penY + g.maxY) * zoom - 1.0f;
      float sy1 = panY - (penY + g.minY) * zoom + 1.0f;

      int px0 = std::max(0, static_cast<int>(std::floor(sx0)));
      int px1 = std::min(width - 1, static_cast<int>(std::ceil(sx1)));
      int py0 = std::max(0, static_cast<int>(std::floor(sy0)));
      int py1 = std::min(height - 1, static_cast<int>(std::ceil(sy1)));

      const float invZoom = 1.0f / zoom;
      for (int py = py0; py <= py1; ++py) {
        float oy = (panY - (py + 0.5f)) * invZoom - penY;
        size_t rowOffset = static_cast<size_t>(py) * static_cast<size_t>(width);
        for (int px = px0; px <= px1; ++px) {
          float ox = ((px + 0.5f) - panX) * invZoom - penX;
          float c = coverage(g.curves.data(), g.curves.size(), {ox, oy}, zoom);
          if (c > 0.0f) {
            covBuf[rowOffset + static_cast<size_t>(px)] =
                sat(covBuf[rowOffset + static_cast<size_t>(px)] + c);
          }
        }
      }
    }

    penX += g.advance;
  }

  constexpr float bgR = 17.0f, bgG = 17.0f, bgB = 27.0f;
  constexpr float fgR = 240.0f, fgG = 244.0f, fgB = 255.0f;

  for (size_t i = 0; i < pixelCount; ++i) {
    float c = covBuf[i];
    rgba[i * 4 + 0] = static_cast<uint8_t>(bgR + c * (fgR - bgR) + 0.5f);
    rgba[i * 4 + 1] = static_cast<uint8_t>(bgG + c * (fgG - bgG) + 0.5f);
    rgba[i * 4 + 2] = static_cast<uint8_t>(bgB + c * (fgB - bgB) + 0.5f);
    rgba[i * 4 + 3] = 255;
  }
}

int main(int argc, char **argv) {
  try {
    FontContext font;
    if (argc > 1) {
      font.file.open(argv[1], std::ios::binary);
    } else {
      font.file.open("../fonts/IoskeleyMono.ttf", std::ios::binary);
      if (!font.file) {
        font.file.open("fonts/IoskeleyMono.ttf", std::ios::binary);
      }
    }
    require(bool(font.file), "failed to find the font file");

    OffsetTable offset = readOffsetTable(font.file);
    auto tables = readTableDirectory(font.file, offset.numTables);
    font.metrics = readMetrics(font.file, tables);
    font.glyfTable = requiredTable(tables, "glyf");
    font.locaOffsets =
        readLoca(font.file, requiredTable(tables, "loca"), font.metrics);
    font.advanceWidths =
        readHmtx(font.file, requiredTable(tables, "hmtx"), font.metrics);

    std::vector<CmapEncodingRecord> cmapRecords =
        readCmap(font.file, requiredTable(tables, "cmap"));
    CmapEncodingRecord cmapFormat4Record =
        readCmapFormat4(font.file, requiredTable(tables, "cmap"), cmapRecords);
    font.cmap4 = readCmapFormat4(font.file, requiredTable(tables, "cmap"),
                                 cmapFormat4Record);

    float lineHeight = float(font.metrics.ascender - font.metrics.descender +
                             font.metrics.lineGap) /
                       float(font.metrics.unitsPerEm);
    if (lineHeight <= 0.0f) {
      lineHeight = 1.2f;
    }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
      std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
      return 1;
    }

    int winW = 1000;
    int winH = 600;
    SDL_Window *window =
        SDL_CreateWindow("GlyphView (SDL3) - Type text | Drag: Pan | Wheel: "
                         "Zoom | Ctrl+0: Reset | Esc: Quit",
                         winW, winH, SDL_WINDOW_RESIZABLE);
    if (!window) {
      std::cerr << "SDL_CreateWindow failed: " << SDL_GetError() << "\n";
      SDL_Quit();
      return 1;
    }

    SDL_Renderer *renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
      std::cerr << "SDL_CreateRenderer failed: " << SDL_GetError() << "\n";
      SDL_DestroyWindow(window);
      SDL_Quit();
      return 1;
    }

    SDL_GetWindowSize(window, &winW, &winH);
    SDL_Texture *texture =
        SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                          SDL_TEXTUREACCESS_STREAMING, winW, winH);
    if (!texture) {
      std::cerr << "SDL_CreateTexture failed: " << SDL_GetError() << "\n";
      SDL_DestroyRenderer(renderer);
      SDL_DestroyWindow(window);
      SDL_Quit();
      return 1;
    }

    SDL_StartTextInput(window);

    std::string text = "GlyphView\nABCabc 0123456789\n";
    constexpr float defaultZoom = 110.0f;
    constexpr float defaultPanX = 60.0f;
    constexpr float defaultPanY = 220.0f;

    float zoom = defaultZoom;
    float panX = defaultPanX;
    float panY = defaultPanY;

    bool dragging = false;
    bool dirty = true;
    bool running = true;

    std::vector<float> covBuf;
    std::vector<uint8_t> rgba;

    auto zoomAt = [&](float factor, float pivotX, float pivotY) {
      float worldX = (pivotX - panX) / zoom;
      float worldY = (panY - pivotY) / zoom;
      float newZoom = std::clamp(zoom * factor, 8.0f, 4096.0f);
      panX = pivotX - worldX * newZoom;
      panY = pivotY + worldY * newZoom;
      zoom = newZoom;
      dirty = true;
    };

    auto handleEvent = [&](const SDL_Event &event) {
      switch (event.type) {
      case SDL_EVENT_QUIT:
        running = false;
        break;

      case SDL_EVENT_WINDOW_RESIZED: {
        int newW = 0, newH = 0;
        SDL_GetWindowSize(window, &newW, &newH);
        if (newW > 0 && newH > 0 && (newW != winW || newH != winH)) {
          winW = newW;
          winH = newH;
          SDL_DestroyTexture(texture);
          texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                      SDL_TEXTUREACCESS_STREAMING, winW, winH);
          dirty = true;
        }
        break;
      }

      case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event.button.button == SDL_BUTTON_LEFT ||
            event.button.button == SDL_BUTTON_MIDDLE) {
          dragging = true;
        }
        break;

      case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button == SDL_BUTTON_LEFT ||
            event.button.button == SDL_BUTTON_MIDDLE) {
          dragging = false;
        }
        break;

      case SDL_EVENT_MOUSE_MOTION:
        if (dragging) {
          panX += event.motion.xrel;
          panY += event.motion.yrel;
          dirty = true;
        }
        break;

      case SDL_EVENT_MOUSE_WHEEL: {
        float mx = 0.0f, my = 0.0f;
        SDL_GetMouseState(&mx, &my);
        float factor = std::pow(1.15f, event.wheel.y);
        zoomAt(factor, mx, my);
        break;
      }

      case SDL_EVENT_TEXT_INPUT:
        if (!(SDL_GetModState() & SDL_KMOD_CTRL)) {
          text += event.text.text;
          dirty = true;
        }
        break;

      case SDL_EVENT_KEY_DOWN: {
        const bool ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
        switch (event.key.key) {
        case SDLK_ESCAPE:
          running = false;
          break;
        case SDLK_Q:
          if (ctrl)
            running = false;
          break;
        case SDLK_BACKSPACE:
          if (ctrl) {
            text.clear();
          } else {
            popUtf8Char(text);
          }
          dirty = true;
          break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
          text.push_back('\n');
          dirty = true;
          break;
        case SDLK_LEFT:
          panX += 40.0f;
          dirty = true;
          break;
        case SDLK_RIGHT:
          panX -= 40.0f;
          dirty = true;
          break;
        case SDLK_UP:
          panY += 40.0f;
          dirty = true;
          break;
        case SDLK_DOWN:
          panY -= 40.0f;
          dirty = true;
          break;
        case SDLK_EQUALS:
        case SDLK_KP_PLUS:
          if (ctrl)
            zoomAt(1.2f, winW * 0.5f, winH * 0.5f);
          break;
        case SDLK_MINUS:
        case SDLK_KP_MINUS:
          if (ctrl)
            zoomAt(1.0f / 1.2f, winW * 0.5f, winH * 0.5f);
          break;
        case SDLK_0:
          if (ctrl) {
            zoom = defaultZoom;
            panX = defaultPanX;
            panY = defaultPanY;
            dirty = true;
          }
          break;
        default:
          break;
        }
        break;
      }

      default:
        break;
      }
    };

    while (running) {
      if (dirty && texture) {
        renderTextToRGBA(font, text, winW, winH, panX, panY, zoom, lineHeight,
                         covBuf, rgba);
        SDL_UpdateTexture(texture, nullptr, rgba.data(), winW * 4);
        dirty = false;
      }

      SDL_RenderClear(renderer);
      if (texture) {
        SDL_RenderTexture(renderer, texture, nullptr, nullptr);
      }
      SDL_RenderPresent(renderer);

      SDL_Event event;
      if (SDL_WaitEvent(&event)) {
        handleEvent(event);
        while (running && SDL_PollEvent(&event)) {
          handleEvent(event);
        }
      }
    }

    SDL_StopTextInput(window);
    if (texture)
      SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();

  } catch (const std::exception &e) {
    std::cerr << "error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
