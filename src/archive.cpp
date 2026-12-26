#include "archive.h"

#include <7z.h>
#include <7zAlloc.h>
#include <7zBuf.h>
#include <7zCrc.h>
#include <Lzma2Dec.h>
#include <miniz.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <new>

namespace pogue::archive {

namespace {

constexpr UInt32 FILES = 10'000; // more than that isn't a game's archive
constexpr size_t STEP = 4u << 20; // memory is taken as it is filled, whatever sizes an archive claims

// The beginning of a file, which grows as more of it is asked for
class Beginning
{
public:
  // `more` unpacks what comes next until the first `end` bytes are there. The file starts at `first`, after others that are packed with it
  Beginning(size_t first, size_t size, std::function<bool(std::vector<uint8_t>& have, size_t end)> more) : first_(first), size_(size), more_(std::move(more)) {}
  std::vector<uint8_t> Read(size_t at, size_t length)
  {
    const size_t from = std::min(at, size_), to = from + std::min(length, size_ - from);
    if (failed || (first_ + to > have_.size() && !more_(have_, first_ + to))) return failed = true, std::vector<uint8_t>();
    return {have_.data() + first_ + from, have_.data() + first_ + to};
  }
  bool failed = false;

private:
  size_t first_, size_;
  std::function<bool(std::vector<uint8_t>&, size_t)> more_;
  std::vector<uint8_t> have_;
};

std::string LookAt(Beginning beginning, const std::string& name, size_t size, const Look& look)
{
  look(name, size, [&](size_t at, size_t length) { return beginning.Read(at, length); });
  return beginning.failed ? "damaged" : "";
}

struct Zip
{
  mz_zip_archive zip{};
  mz_zip_archive_file_stat chosen{};
  std::string problem;

  Zip(const fs::path& path, const Wanted& wanted)
  {
    // Cleared, as damaged data can ask for what was never unpacked
    zip.m_pAlloc = [](void*, size_t items, size_t size) { return std::calloc(items, size); };
    if (!mz_zip_reader_init_file(&zip, path.c_str(), 0))
    {
      problem = "damaged";
      return;
    }
    int count = 0;
    const mz_uint files = std::min<mz_uint>(mz_zip_reader_get_num_files(&zip), FILES);
    for (mz_uint i = 0; i < files; ++i)
    {
      mz_zip_archive_file_stat each;
      if (!mz_zip_reader_file_stat(&zip, i, &each) || each.m_is_directory || !wanted(each.m_filename)) continue;
      if (++count == 1) chosen = each;
    }
    if (count != 1) problem = count ? "several-games" : "missing";
    else if (chosen.m_uncomp_size > MOST || !chosen.m_comp_size || !chosen.m_is_supported) problem = "damaged";
  }
  ~Zip() { mz_zip_reader_end(&zip); }
};

Found ReadZip(const fs::path& path, const Wanted& wanted)
{
  Zip zip(path, wanted);
  Found found;
  found.problem = zip.problem;
  if (!found.problem.empty()) return found;
  found.name = zip.chosen.m_filename;
  found.data = {std::unique_ptr<uint8_t[]>(new uint8_t[size_t(zip.chosen.m_uncomp_size)]), size_t(zip.chosen.m_uncomp_size)};
  if (!mz_zip_reader_extract_to_mem(&zip.zip, zip.chosen.m_file_index, found.data.data.get(), found.data.size, 0)) found.data = {}, found.problem = "damaged";
  return found;
}

std::string LookInZip(const fs::path& path, const Wanted& wanted, const Look& look)
{
  Zip zip(path, wanted);
  if (!zip.problem.empty()) return zip.problem;
  const std::unique_ptr<mz_zip_reader_extract_iter_state, mz_bool (*)(mz_zip_reader_extract_iter_state*)> unpacker(
    mz_zip_reader_extract_iter_new(&zip.zip, zip.chosen.m_file_index, 0), mz_zip_reader_extract_iter_free);
  if (!unpacker) return "damaged";
  const auto more = [&](std::vector<uint8_t>& have, size_t end) {
    while (have.size() < end)
    {
      const size_t before = have.size(), size = std::min(end - before, STEP);
      have.resize(before + size);
      if (mz_zip_reader_extract_iter_read(unpacker.get(), have.data() + before, size) != size) return false;
    }
    return true;
  };
  return LookAt({0, size_t(zip.chosen.m_uncomp_size), more}, zip.chosen.m_filename, size_t(zip.chosen.m_uncomp_size), look);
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
constexpr size_t MOST_AT_ONCE = 1u << 30;
void* Allocate(ISzAllocPtr, size_t size) { return size && size <= MOST_AT_ONCE ? std::malloc(size) : nullptr; }
void Free(ISzAllocPtr, void* address) { std::free(address); }

std::string Name(const CSzArEx& archive, UInt32 index)
{
  const size_t size = SzArEx_GetFileNameUtf16(&archive, index, nullptr);
  if (!size || size > 4096) return {};
  std::vector<UInt16> wide(size);
  SzArEx_GetFileNameUtf16(&archive, index, wide.data());
  return Utf8(std::u16string(wide.begin(), wide.end() - 1));
}

constexpr ISzAlloc MEMORY{Allocate, Free};

struct SevenZip
{
  std::unique_ptr<std::FILE, int (*)(std::FILE*)> file;
  File input;
  std::vector<Byte> buffer = std::vector<Byte>(INPUT);
  CLookToRead2 stream;
  CSzArEx archive;
  UInt32 chosen = 0;
  std::string problem;

  static constexpr size_t INPUT = 1 << 18;

  SevenZip(const fs::path& path, const Wanted& wanted) : file(std::fopen(path.c_str(), "rbe"), std::fclose), input{{ReadSome, Seek}, file.get()}
  {
    static const bool prepared = (CrcGenerateTable(), true);
    (void)prepared;
    SzArEx_Init(&archive);
    LookToRead2_CreateVTable(&stream, False);
    stream.buf = buffer.data(), stream.bufSize = buffer.size();
    stream.realStream = &input.stream;
    LookToRead2_INIT(&stream)
    if (!file || SzArEx_Open(&archive, &stream.vt, &MEMORY, &MEMORY) != SZ_OK)
    {
      problem = "damaged";
      return;
    }
    int count = 0;
    for (UInt32 i = 0; i < std::min(archive.NumFiles, FILES); ++i)
      if (!SzArEx_IsDir(&archive, i) && wanted(Name(archive, i)) && ++count == 1) chosen = i;
    if (count != 1) problem = count ? "several-games" : "missing";
    else if (SzArEx_GetFileSize(&archive, chosen) > MOST) problem = "damaged";
  }
  SevenZip(const SevenZip&) = delete;
  ~SevenZip() { SzArEx_Free(&archive, &MEMORY); }
};

Found Extract(SevenZip& from)
{
  Found found;
  UInt32 block = 0xFFFFFFFF;
  Byte* out = nullptr;
  size_t out_size = 0, offset = 0, size = 0;
  if (SzArEx_Extract(&from.archive, &from.stream.vt, from.chosen, &block, &out, &out_size, &offset, &size, &MEMORY, &MEMORY) == SZ_OK)
  {
    found.name = Name(from.archive, from.chosen);
    found.data = {std::unique_ptr<uint8_t[]>(new uint8_t[size]), size};
    if (size) std::memcpy(found.data.data.get(), out + offset, size);
  }
  else found.problem = "damaged";
  ISzAlloc_Free(&MEMORY, out);
  return found;
}

Found Read7z(const fs::path& path, const Wanted& wanted)
{
  SevenZip from(path, wanted);
  if (from.problem.empty()) return Extract(from);
  return {{}, from.problem, {}};
}

// A block of files packed with LZMA or LZMA2 alone, as nearly all are, unpacked from its start on. The library itself only does whole ones
class Block
{
public:
  explicit Block(SevenZip& from) : from_(from) { Lzma2Dec_CONSTRUCT(&two_) }
  Block(const Block&) = delete;
  ~Block() { Lzma2Dec_FreeProbs(&two_, &MEMORY); }

  // False: another way of packing, or damaged
  bool Open(UInt32 number)
  {
    const CSzAr& all = from_.archive.db;
    const Byte* const about = all.CodersData + all.FoCodersOffsets[number];
    CSzData left{about, all.FoCodersOffsets[size_t(number) + 1] - all.FoCodersOffsets[number]};
    CSzFolder folder;
    if (SzGetNextFolderItem(&folder, &left) != SZ_OK || left.Size || folder.NumCoders != 1 || folder.NumPackStreams != 1 || folder.UnpackStream) return false;
    const CSzCoderInfo& coder = folder.Coders[0];
    const Byte* const settings = about + coder.PropsOffset;
    one_ = coder.MethodID == 0x30101;
    if (one_ ? LzmaDec_AllocateProbs(&two_.decoder, settings, coder.PropsSize, &MEMORY) != SZ_OK
             : coder.MethodID != 0x21 || coder.PropsSize != 1 || Lzma2Dec_AllocateProbs(&two_, settings[0], &MEMORY) != SZ_OK)
      return false;
    if (one_) LzmaDec_Init(&two_.decoder);
    else Lzma2Dec_Init(&two_);
    const UInt64* const packed = all.PackPositions + all.FoStartPackStreamIndex[number];
    packed_ = packed[1] - packed[0];
    return LookInStream_SeekTo(&from_.stream.vt, from_.archive.dataPos + packed[0]) == SZ_OK;
  }

  bool More(std::vector<uint8_t>& have, size_t end)
  {
    CLzmaDec& state = two_.decoder;
    while (state.dicPos < end)
    {
      // What was unpacked is where the next part copies from
      if (state.dicPos == have.size()) have.resize(std::min(end, have.size() + STEP));
      state.dic = have.data(), state.dicBufSize = have.size();
      const void* in = nullptr;
      size_t size = size_t(std::min<UInt64>(packed_, SevenZip::INPUT));
      if (ILookInStream_Look(&from_.stream.vt, &in, &size) != SZ_OK) return false;
      const size_t before = state.dicPos;
      ELzmaStatus status;
      if ((one_ ? LzmaDec_DecodeToDic(&state, have.size(), static_cast<const Byte*>(in), &size, LZMA_FINISH_ANY, &status)
                : Lzma2Dec_DecodeToDic(&two_, have.size(), static_cast<const Byte*>(in), &size, LZMA_FINISH_ANY, &status)) != SZ_OK ||
          ILookInStream_Skip(&from_.stream.vt, size) != SZ_OK || (!size && state.dicPos == before))
        return false;
      packed_ -= size;
    }
    return true;
  }

private:
  SevenZip& from_;
  CLzma2Dec two_; // with one for LZMA in it
  bool one_ = false;
  UInt64 packed_ = 0; // that is left
};

std::string LookIn7z(const fs::path& path, const Wanted& wanted, const Look& look)
{
  SevenZip from(path, wanted);
  if (!from.problem.empty()) return from.problem;
  const CSzArEx& archive = from.archive;
  const std::string name = Name(archive, from.chosen);
  const size_t size = size_t(SzArEx_GetFileSize(&archive, from.chosen));
  if (const UInt32 number = archive.FileToFolder[from.chosen]; number != UInt32(-1))
  {
    const UInt64 first = archive.UnpackPositions[from.chosen] - archive.UnpackPositions[archive.FolderToFile[number]];
    const UInt64 all = SzAr_GetFolderUnpackSize(&archive.db, number);
    if (first > all || size > all - first) return "damaged";
    Block block(from);
    if (all <= MOST_AT_ONCE && block.Open(number))
      return LookAt({size_t(first), size, [&](std::vector<uint8_t>& have, size_t end) { return block.More(have, end); }}, name, size, look);
  }
  Found found = Extract(from);
  if (!found.problem.empty()) return found.problem;
  const auto whole = [&](std::vector<uint8_t>& have, size_t) { return have.assign(found.data.data.get(), found.data.data.get() + found.data.size), true; };
  return LookAt({0, found.data.size, whole}, name, found.data.size, look);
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

namespace {

bool BeginsLikeZip(const fs::path& path)
{
  std::FILE* file = std::fopen(path.c_str(), "rbe");
  char first = 0;
  if (file) first = char(std::fgetc(file)), std::fclose(file);
  return first == 'P';
}

} // namespace

Found Read(const fs::path& path, const Wanted& wanted) { return BeginsLikeZip(path) ? ReadZip(path, wanted) : Read7z(path, wanted); }

std::string LookInside(const fs::path& path, const Wanted& wanted, const Look& look)
{
  try
  {
    return BeginsLikeZip(path) ? LookInZip(path, wanted, look) : LookIn7z(path, wanted, look);
  }
  catch (const std::bad_alloc&)
  {
    return "damaged";
  }
}

} // namespace pogue::archive
