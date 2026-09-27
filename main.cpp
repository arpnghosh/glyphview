#include <cstdint>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <ostream>
#include <stdexcept>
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

FontMetrics readMetrics(
    std::ifstream& file,
    const std::unordered_map<std::string, TableRecord>& tables) {
  FontMetrics metrics;

  const TableRecord& head = requiredTable(tables, "head");
  seekTo(file, head.offset + 18);
  metrics.unitsPerEm = readU16BE(file);
  seekTo(file, head.offset + 50);
  metrics.indexToLocFormat = readI16BE(file);
  require(metrics.indexToLocFormat == 0 || metrics.indexToLocFormat == 1,
          "unsupported indexToLocFormat");

  const TableRecord& maxp = requiredTable(tables, "maxp");
  seekTo(file, maxp.offset + 4);
  metrics.numGlyphs = readU16BE(file);

  const TableRecord& hhea = requiredTable(tables, "hhea");
  seekTo(file, hhea.offset + 4);
  metrics.ascender = readI16BE(file);
  metrics.descender = readI16BE(file);
  metrics.lineGap = readI16BE(file);
  seekTo(file, hhea.offset + 34);
  metrics.numberOfHMetrics = readU16BE(file);
  require(metrics.numberOfHMetrics > 0, "invalid numberOfHMetrics");

  return metrics;
}

std::vector<uint32_t> readLoca(
    std::ifstream& file,
    const TableRecord& loca,
    const FontMetrics& metrics) {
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

std::vector<CmapEncodingRecord> readCmap(std::ifstream& file, const TableRecord& cmap) {
  
  std::vector<CmapEncodingRecord> CmapEncodingRecords;
  
  file.seekg(cmap.offset);
  
  uint16_t version = readU16BE(file);
  uint16_t numTables = readU16BE(file);

  for (uint16_t i = 0; i < numTables ; i++) {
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

CmapEncodingRecord readCmapFormat4(std::ifstream& file, const TableRecord& cmap ,std::vector<CmapEncodingRecord> &records) {
  for (const auto& record : records) {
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

format4 readCmapFormat4(std::ifstream& file, const TableRecord& cmap, const CmapEncodingRecord& record) {
  require(record.offset <= cmap.length, "cmap format 4 offset is out of bounds");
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
  require(subtable.reservedPad == 0,
          "invalid cmap format 4 reserved padding");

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

uint16_t getGlyphId(std::ifstream&, const format4& table, uint16_t codepoint) {
  const uint16_t segCount = table.segCountX2 / 2;
  require(table.startCode.size() >= segCount &&
              table.endCode.size() >= segCount &&
              table.idDelta.size() >= segCount &&
              table.idRangeOffset.size() >= segCount,
          "incomplete cmap format 4 segment arrays");

  for (uint16_t i = 0; i < segCount; i++) {
    if (codepoint < table.startCode[i]) continue;
    if (codepoint > table.endCode[i]) continue;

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

int main() {
  try {
    std::ifstream file("IoskeleyMono-Regular.ttf", std::ios::binary);
    require(bool(file), "fai");

    OffsetTable offset = readOffsetTable(file);

    std::cout << "sfnt version: 0x" << std::hex << std::setw(8)
              << std::setfill('0') << offset.sfntVersion << std::dec << "\n";
    std::cout << "num tables: " << offset.numTables << "\n";

    auto tables = readTableDirectory(file, offset.numTables);

    for (const auto& [tag, record] : tables) {
      std::cout << "tag=" << tag
                << " offset=" << record.offset
                << " length=" << record.length
                << " checksum=" << record.checksum
                << "\n";
    }
    
  FontMetrics metrics = readMetrics(file, tables);
  std::cout << "unitsPerEm: " << metrics.unitsPerEm << "\n";
  std::cout << "indexToLocFormat: " << metrics.indexToLocFormat << "\n";
  std::cout << "numGlyphs: " << metrics.numGlyphs << "\n";

  // std::vector<uint32_t> loca = readLoca(file, requiredTable(tables, "loca"), metrics);
  // for (size_t i = 0; i < std::min<size_t>(10, loca.size()); i++) {
    // std::cout << "  " << i << ": " << loca[i] << "\n";
  // }

  std::vector<CmapEncodingRecord> cmapEncodingRecords = readCmap(file, requiredTable(tables, "cmap")); 

  CmapEncodingRecord cmapFormat4 = readCmapFormat4(file, requiredTable(tables, "cmap"), cmapEncodingRecords);

  std::cout << "offset :" << cmapFormat4.offset << std::endl << "encodingID :" << cmapFormat4.encodingID << std::endl << "platformID:" << cmapFormat4.platformID << std::endl;

  format4 format4Table = readCmapFormat4(
      file, requiredTable(tables, "cmap"), cmapFormat4);
  const uint16_t sampleCodepoint = static_cast<uint16_t>('A');
  const uint16_t sampleGlyphId =
      getGlyphId(file, format4Table, sampleCodepoint);
  std::cout << "glyph ID for 'A': " << sampleGlyphId << "\n";

  } catch (const std::exception &e) {
    std::cerr << "error: " << e.what() << "\n";
    return 1;
  }

  return 0;
}
