/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** Smoke test for the port bring-up: links every ported core library and checks the
** assumptions that break on 64-bit / non-Windows platforms.
*/
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <string>
#include <vector>

#include "always.h"
#include "bittype.h"
#include "chunkio.h"
#include "crc.h"
#include "ffactory.h"
#include "mixfile.h"
#include "realcrc.h"
#include "pointerremap.h"
#include "rawfile.h"
#include "registry.h"
#include "saveload.h"
#include "vector3.h"
#include "wwstring.h"

static int failures = 0;

#define CHECK(cond)                                                                                                    \
  do {                                                                                                                 \
    if (!(cond)) {                                                                                                     \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                      \
      ++failures;                                                                                                      \
    }                                                                                                                  \
  } while (0)

static void test_type_sizes() {
  CHECK(sizeof(uint8) == 1);
  CHECK(sizeof(uint16) == 2);
  CHECK(sizeof(uint32) == 4);
  CHECK(sizeof(sint32) == 4);
  CHECK(sizeof(DWORD) == 4);
  CHECK(sizeof(ULONG) == 4);
  CHECK(sizeof(LONG) == 4);
  CHECK(sizeof(Vector3) == 12);
}

static void test_strings() {
  StringClass s;
  s.Format("%s-%d", "renegade", 2002);
  CHECK(s == "renegade-2002");
  StringClass tmp(0u, true); // was ambiguous on 64-bit
  tmp = "x";
  CHECK(tmp.Get_Length() == 1);
  CHECK(_stricmp("GDI", "gdi") == 0);
  char buf[16];
  CHECK(std::string(_itoa(-42, buf, 10)) == "-42");
  char drive[_MAX_DRIVE], dir[_MAX_DIR], fname[_MAX_FNAME], ext[_MAX_EXT];
  _splitpath("C:\\Westwood\\Renegade\\data\\always.dat", drive, dir, fname, ext);
  CHECK(std::string(dir) == "\\Westwood\\Renegade\\data\\");
  CHECK(std::string(fname) == "always" && std::string(ext) == ".dat");
}

static void test_rotate() {
  // _lrotl must rotate 32 bits like MSVC, not 64.
  CHECK(_lrotl(0x80000001u, 1) == 0x00000003u);
  // Reference value computed by the original 32-bit Windows CRC::Memory.
  unsigned char data[] = {'r', 'e', 'n', 'e', 'g', 'a', 'd', 'e'};
  CHECK(CRC::Memory(data, sizeof(data), 0) == 0xE258E908u); // == zlib crc32("renegade")

  // CRCEngine (network version checks). Reference computed with the 32-bit Windows algorithm.
  const char *text = "Renegade 1.037 build";
  CHECK((uint32)CRCEngine()(text, (int)strlen(text)) == 0x6B6EFCB6u);
}

static void test_registry(const std::string &dir) {
  std::string file = dir + "/registry.ini";
  setenv("REBEL_REGISTRY_FILE", file.c_str(), 1);
  {
    RegistryClass reg("Software\\CnC_Rebel\\Rebel\\Test");
    CHECK(reg.Is_Valid());
    reg.Set_Int("Int", -7);
    reg.Set_Float("Float", 1.5f);
    reg.Set_String("Name", "Havoc = GDI [commando]");
    unsigned char bin[3] = {1, 2, 255};
    reg.Set_Bin("Bin", bin, 3);
  }
  RegistryClass reg("Software\\CnC_Rebel\\Rebel\\Test", false);
  CHECK(reg.Is_Valid());
  CHECK(reg.Get_Int("Int") == -7);
  CHECK(reg.Get_Float("Float") == 1.5f);
  StringClass name;
  reg.Get_String("Name", name);
  CHECK(name == "Havoc = GDI [commando]");
  unsigned char bin[3] = {};
  CHECK(reg.Get_Bin_Size("Bin") == 3);
  reg.Get_Bin("Bin", bin, 3);
  CHECK(bin[2] == 255);
  CHECK(reg.Get_Int("Missing", 99) == 99);
  CHECK(!RegistryClass::Exists("Software\\Nope"));
}

static void test_pointer_ids() {
  int a = 0, b = 0;
  uint32 id_a = SaveLoadSystemClass::Pointer_To_ID(&a);
  uint32 id_b = SaveLoadSystemClass::Pointer_To_ID(&b);
  CHECK(id_a != 0 && id_b != 0 && id_a != id_b);
  CHECK(SaveLoadSystemClass::Pointer_To_ID(&a) == id_a);
  CHECK(SaveLoadSystemClass::Pointer_To_ID(nullptr) == 0);

  // A 32-bit ID read into the low half of an uninitialised 64-bit pointer must still remap.
  int new_a = 0, new_b = 0;
  PointerRemapClass remap;
  remap.Register_Pointer(SaveLoadSystemClass::Old_Pointer(id_a), &new_a);
  remap.Register_Pointer(SaveLoadSystemClass::Old_Pointer(0x12345678u), &new_b); // a Windows-era address
  void *slot_a = reinterpret_cast<void *>(static_cast<uintptr_t>(0xDEADBEEF00000000ull | id_a));
  void *slot_b = SaveLoadSystemClass::Old_Pointer(0x12345678u);
#ifdef WWDEBUG
  remap.Request_Pointer_Remap(&slot_a, __FILE__, __LINE__);
  remap.Request_Pointer_Remap(&slot_b, __FILE__, __LINE__);
#else
  remap.Request_Pointer_Remap(&slot_a);
  remap.Request_Pointer_Remap(&slot_b);
#endif
  remap.Process();
  CHECK(slot_a == &new_a);
  CHECK(slot_b == &new_b);
}

static void test_chunks(const std::string &dir) {
  std::string path = dir + "/chunks.bin";
  uint32 values[3] = {0x11223344u, 0xCAFEBABEu, 7};
  {
    RawFileClass file(path.c_str());
    CHECK(file.Open(FileClass::WRITE));
    ChunkSaveClass csave(&file);
    csave.Begin_Chunk(0x100);
    csave.Write(values, sizeof(values));
    csave.End_Chunk();
    file.Close();
  }
  RawFileClass file(path.c_str());
  CHECK(file.Size() == 8 + (int)sizeof(values)); // 4-byte id + 4-byte size + payload
  CHECK(file.Open(FileClass::READ));
  ChunkLoadClass cload(&file);
  CHECK(cload.Open_Chunk());
  CHECK(cload.Cur_Chunk_ID() == 0x100);
  CHECK(cload.Cur_Chunk_Length() == sizeof(values));
  uint32 read[3] = {};
  cload.Read(read, sizeof(read));
  CHECK(read[1] == 0xCAFEBABEu);
  cload.Close_Chunk();
  file.Close();
}

// Builds a MIX archive byte by byte, exactly as the 32-bit Windows tools lay it out, and
// reads it back through MixFileFactoryClass. Catches any on-disk struct that grew on 64-bit.
static void put32(std::string &out, uint32 v) {
  for (int i = 0; i < 4; ++i) out += char((v >> (8 * i)) & 0xff);
}

static void test_mix_archive(const std::string &dir) {
  struct Entry {
    const char *name;
    std::string data;
  };
  std::vector<Entry> entries = {{"README.TXT", "GDI wins"}, {"m01.lsd", std::string("\x01\x00\xff\x7f", 4)}};

  std::string body; // file data starts right after the 16-byte header
  std::vector<uint32> offsets;
  for (auto &e : entries) {
    offsets.push_back((uint32)body.size());
    body += e.data;
  }
  // File table, sorted by CRC_Stringi (case-insensitive CRC32), like MixFileCreator.
  std::vector<size_t> order = {0, 1};
  std::sort(order.begin(), order.end(),
            [&](size_t a, size_t b) { return CRC_Stringi(entries[a].name) < CRC_Stringi(entries[b].name); });
  uint32 header_offset = 16 + (uint32)body.size();
  std::string table;
  put32(table, (uint32)entries.size());
  for (size_t i : order) {
    put32(table, (uint32)CRC_Stringi(entries[i].name));
    put32(table, offsets[i] + 16);
    put32(table, (uint32)entries[i].data.size());
  }
  uint32 names_offset = header_offset + (uint32)table.size();
  std::string names;
  put32(names, (uint32)entries.size());
  for (size_t i : order) {
    names += char(strlen(entries[i].name) + 1);
    names += entries[i].name;
    names += '\0';
  }
  std::string mix = "MIX1";
  put32(mix, header_offset);
  put32(mix, names_offset);
  put32(mix, 0);
  mix += body + table + names;

  std::string path = dir + "/test.mix";
  FILE *f = fopen(path.c_str(), "wb");
  fwrite(mix.data(), 1, mix.size(), f);
  fclose(f);

  SimpleFileFactoryClass disk;
  MixFileFactoryClass archive(path.c_str(), &disk);
  CHECK(archive.Is_Valid());

  FileClass *file = archive.Get_File("readme.txt"); // lookup is case-insensitive
  CHECK(file != nullptr);
  if (file) {
    file->Open();
    char buf[16] = {};
    CHECK(file->Size() == 8);
    CHECK(file->Read(buf, 8) == 8);
    CHECK(std::string(buf, 8) == "GDI wins");
    archive.Return_File(file);
  }
  CHECK(archive.Get_File("missing.w3d") == nullptr);

  DynamicVectorClass<StringClass> list;
  CHECK(archive.Build_Filename_List(list));
  CHECK(list.Count() == 2);
}

int main() {
  char tmpl[] = "/tmp/rebel_smoke_XXXXXX";
  const char *dir = mkdtemp(tmpl);
  if (!dir) {
    std::printf("cannot create temp dir\n");
    return 2;
  }
  test_type_sizes();
  test_strings();
  test_rotate();
  test_registry(dir);
  test_pointer_ids();
  test_chunks(dir);
  test_mix_archive(dir);
  std::printf(failures ? "port_smoke: %d FAILURES\n" : "port_smoke: all checks passed\n", failures);
  return failures ? 1 : 0;
}
