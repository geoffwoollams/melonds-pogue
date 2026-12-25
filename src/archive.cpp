#include "archive.h"

#include <7z.h>
#include <7zAlloc.h>
#include <7zBuf.h>
#include <7zCrc.h>
#include <miniz.h>

#include <cstdio>
#include <cstring>
#include <memory>

namespace pogue::archive {

namespace {

constexpr UInt32 FILES = 10'000; // more than that isn't a game's archive

Found ReadZip(const fs::path& path, const std::function<bool(const std::string&)>& wanted)
{
  Found found;
  mz_zip_archive zip{};
  if (!mz_zip_reader_init_file(&zip, path.c_str(), 0)) return {{}, "damaged", {}};
  mz_zip_archive_file_stat chosen{};
  int count = 0;
  const mz_uint files = std::min<mz_uint>(mz_zip_reader_get_num_files(&zip), FILES);
  for (mz_uint i = 0; i < files; ++i)
  {
    mz_zip_archive_file_stat each;
    if (!mz_zip_reader_file_stat(&zip, i, &each) || each.m_is_directory || !wanted(each.m_filename)) continue;
    if (++count == 1) chosen = each;
  }
  if (count != 1) found.problem = count ? "several-games" : "missing";
  else if (chosen.m_uncomp_size > MOST || !chosen.m_comp_size || !chosen.m_is_supported) found.problem = "damaged";
  else
  {
    found.name = chosen.m_filename;
    found.data = {std::unique_ptr<uint8_t[]>(new uint8_t[size_t(chosen.m_uncomp_size)]), size_t(chosen.m_uncomp_size)};
    if (!mz_zip_reader_extract_to_mem(&zip, chosen.m_file_index, found.data.data.get(), found.data.size, 0)) found.data = {}, found.problem = "damaged";
  }
  mz_zip_reader_end(&zip);
  return found;
}

struct File
{
  ISeekInStream stream;
  std::FILE* file;
};

SRes ReadSome(ISeekInStreamPtr stream, void* data, size_t* size)
{
  std::FILE* file = Z7_CONTAINER_FROM_VTBL(stream, File, stream)->file;
  *size = std::fread(data, 1, *size, file);
  return std::ferror(file) ? SZ_ERROR_READ : SZ_OK;
}

SRes Seek(ISeekInStreamPtr stream, Int64* at, ESzSeek from)
{
  std::FILE* file = Z7_CONTAINER_FROM_VTBL(stream, File, stream)->file;
  if (fseeko(file, off_t(*at), from == SZ_SEEK_SET ? SEEK_SET : from == SZ_SEEK_CUR ? SEEK_CUR : SEEK_END)) return SZ_ERROR_READ;
  *at = ftello(file);
  return SZ_OK;
}

// A damaged archive can ask for any amount
void* Allocate(ISzAllocPtr, size_t size) { return size && size <= size_t(1) << 30 ? std::malloc(size) : nullptr; }
void Free(ISzAllocPtr, void* address) { std::free(address); }

std::string Name(const CSzArEx& archive, UInt32 index)
{
  const size_t size = SzArEx_GetFileNameUtf16(&archive, index, nullptr);
  if (!size || size > 4096) return {};
  std::vector<UInt16> wide(size);
  SzArEx_GetFileNameUtf16(&archive, index, wide.data());
  return Utf8(std::u16string(wide.begin(), wide.end() - 1));
}

Found Read7z(const fs::path& path, const std::function<bool(const std::string&)>& wanted)
{
  static const bool prepared = (CrcGenerateTable(), true);
  (void)prepared;
  const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(std::fopen(path.c_str(), "rbe"), std::fclose);
  if (!file) return {{}, "damaged", {}};
  const ISzAlloc memory{Allocate, Free};
  File input{{ReadSome, Seek}, file.get()};
  std::vector<Byte> buffer(1 << 18);
  CLookToRead2 look;
  LookToRead2_CreateVTable(&look, False);
  look.buf = buffer.data(), look.bufSize = buffer.size();
  look.realStream = &input.stream;
  LookToRead2_INIT(&look)
  CSzArEx archive;
  SzArEx_Init(&archive);
  Found found;
  if (SzArEx_Open(&archive, &look.vt, &memory, &memory) != SZ_OK) found.problem = "damaged";
  else
  {
    UInt32 chosen = 0;
    int count = 0;
    for (UInt32 i = 0; i < std::min(archive.NumFiles, FILES); ++i)
      if (!SzArEx_IsDir(&archive, i) && wanted(Name(archive, i)) && ++count == 1) chosen = i;
    if (count != 1) found.problem = count ? "several-games" : "missing";
    else if (SzArEx_GetFileSize(&archive, chosen) > MOST) found.problem = "damaged";
    else
    {
      UInt32 block = 0xFFFFFFFF;
      Byte* out = nullptr;
      size_t out_size = 0, offset = 0, size = 0;
      const SRes result = SzArEx_Extract(&archive, &look.vt, chosen, &block, &out, &out_size, &offset, &size, &memory, &memory);
      if (result == SZ_OK)
      {
        found.name = Name(archive, chosen);
        found.data = {std::unique_ptr<uint8_t[]>(new uint8_t[size]), size};
        if (size) std::memcpy(found.data.data.get(), out + offset, size);
      }
      else found.problem = "damaged";
      ISzAlloc_Free(&memory, out);
    }
  }
  SzArEx_Free(&archive, &memory);
  return found;
}

} // namespace

bool Is(const fs::path& path)
{
  uint8_t start[6] = {};
  if (std::FILE* file = std::fopen(path.c_str(), "rbe"))
  {
    [[maybe_unused]] const size_t got = std::fread(start, 1, sizeof start, file);
    std::fclose(file);
  }
  return !std::memcmp(start, "PK\3\4", 4) || !std::memcmp(start, k7zSignature, 6);
}

Found Read(const fs::path& path, const std::function<bool(const std::string& name)>& wanted)
{
  std::FILE* file = std::fopen(path.c_str(), "rbe");
  char first = 0;
  if (file) first = char(std::fgetc(file)), std::fclose(file);
  return first == 'P' ? ReadZip(path, wanted) : Read7z(path, wanted);
}

} // namespace pogue::archive
