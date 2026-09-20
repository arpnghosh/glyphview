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

// parse format 4 subtable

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

  std::cout << "offset :" << cmapFormat4.offset << std::endl << "encodingID :" << cmapFormat4.encodingID << std::endl << "platformID :" << cmapFormat4.platformID << std::endl;

  } catch (const std::exception &e) {
    std::cerr << "error: " << e.what() << "\n";
    return 1;
  }

  return 0;
}
