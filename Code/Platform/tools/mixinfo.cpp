/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** rebel_mixinfo: inspect the game's MIX archives (always.dat, *.mix) with the ported WWLib.
**
**   rebel_mixinfo <archive>                    list the files inside
**   rebel_mixinfo <archive> <name> [out_file]  extract one file (default: ./<name>)
**   rebel_mixinfo <archive> --chunks <name>    dump the W3D chunk tree of one file
*/
#include <cstdio>
#include <cstring>
#include <string>

#include "always.h"
#include "chunkio.h"
#include "ffactory.h"
#include "mixfile.h"
#include "rawfile.h"
#include "wwstring.h"

static void dump_chunks(ChunkLoadClass &cload, int depth, int &count) {
  while (cload.Open_Chunk()) {
    ++count;
    std::printf("%*s0x%08X  %u bytes%s\n", depth * 2, "", (unsigned)cload.Cur_Chunk_ID(),
                (unsigned)cload.Cur_Chunk_Length(), cload.Contains_Chunks() ? "  {" : "");
    if (cload.Contains_Chunks() && depth < 8) {
      dump_chunks(cload, depth + 1, count);
      std::printf("%*s}\n", depth * 2, "");
    }
    cload.Close_Chunk();
  }
}

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <archive> [<name> [out_file] | --chunks <name>]\n", argv[0]);
    return 2;
  }
  SimpleFileFactoryClass disk;
  MixFileFactoryClass archive(argv[1], &disk);
  if (!archive.Is_Valid()) {
    std::fprintf(stderr, "%s: not a valid MIX archive\n", argv[1]);
    return 1;
  }

  if (argc == 2) {
    DynamicVectorClass<StringClass> names;
    archive.Build_Filename_List(names);
    long long total = 0;
    for (int i = 0; i < names.Count(); ++i) {
      FileClass *file = archive.Get_File(names[i]);
      int size = -1;
      if (file) {
        file->Open();
        size = file->Size();
        archive.Return_File(file);
      }
      if (size >= 0) total += size;
      std::printf("%10d  %s%s\n", size, names[i].Peek_Buffer(), size < 0 ? "   <-- NOT FOUND BY CRC" : "");
    }
    std::printf("%d files, %lld bytes\n", names.Count(), total);
    return 0;
  }

  bool chunks = std::strcmp(argv[2], "--chunks") == 0;
  const char *name = chunks ? (argc > 3 ? argv[3] : nullptr) : argv[2];
  if (!name) {
    std::fprintf(stderr, "missing file name\n");
    return 2;
  }
  FileClass *file = archive.Get_File(name);
  if (!file) {
    std::fprintf(stderr, "%s: not in archive\n", name);
    return 1;
  }
  file->Open();

  if (chunks) {
    ChunkLoadClass cload(file);
    int count = 0;
    dump_chunks(cload, 0, count);
    std::printf("%d chunks\n", count);
    archive.Return_File(file);
    return count > 0 ? 0 : 1;
  }

  std::string out = argc > 3 ? argv[3] : name;
  for (char &c : out) {
    if (c == '\\' || c == '/') c = '_';
  }
  FILE *dst = std::fopen(out.c_str(), "wb");
  if (!dst) {
    std::fprintf(stderr, "cannot write %s\n", out.c_str());
    return 1;
  }
  char buffer[64 * 1024];
  int size = file->Size(), done = 0;
  while (done < size) {
    int n = file->Read(buffer, size - done < (int)sizeof(buffer) ? size - done : (int)sizeof(buffer));
    if (n <= 0) break;
    std::fwrite(buffer, 1, (size_t)n, dst);
    done += n;
  }
  std::fclose(dst);
  archive.Return_File(file);
  std::printf("extracted %s (%d bytes) -> %s\n", name, done, out.c_str());
  return done == size ? 0 : 1;
}
