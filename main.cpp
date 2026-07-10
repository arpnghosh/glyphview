#include <cstdint>
#include <fstream>
#include <iostream>

int main() {
  
  std::ifstream reader("IoskeleyMono-Regular.ttf", std::ios::binary);
  if (!reader) {
    std::cerr << "failed to open font file\n";
    return 1;
  }

  reader.seekg(4, std::ios::cur);

  uint16_t raw;
  reader.read(reinterpret_cast<char*>(&raw), sizeof(raw));
  if (!reader) {
    std::cerr << "failed to read\n";
    return 1;
  }

  uint16_t value = (raw >> 8 ) | (raw << 8);

  std::cout << value << std::endl;
  
  return 0;
} 
