#include "VivifyPackedCache.hpp"
#include <mutex>
#include "VivifyCameraTextureUsageR138.hpp"
#include "VivifyWireframePolicy.hpp"
#include "VivifyInstanceBindingsR123.hpp"
#include "VivifyInstanceContractR126.hpp"
#include "VivifyParticleContractR128.hpp"
#include "VivifyBundleConvert.hpp"
#include "VivifyNativeFluxRepair.hpp"
#include "VivifyCompatibilityR132.hpp"
#include "VivifyNativeGeometryLowering.hpp"
#include "VivifyNativeWireframe117.hpp"
#include "VivifyGrassLowering.hpp"
#include "VivifyGeometryLowering.hpp"
#include "VivifyGeometrySpecialization.hpp"
#include "VivifyMaterialSpecialization.hpp"
#include "VivifySerializedFile.hpp"
#include "VivifyTextureDecode.hpp"
#include "VivifyDxbc.hpp"
#include "VivifyStereoBindings.hpp"
#include "VivifyNativeGrabFix.hpp"
#include "VivifyClearWaterDepth.hpp"
#include "VivifyFinalEffects.hpp"
#include "VivifyAreaLitReconstruction.hpp"
#include "VivifyAreaLitNativePrecision.hpp"
#include "VivifyAreaLitArithmetic.hpp"
#include "VivifyAreaLitBounds.hpp"
#include "VivifyTriangleTessellation.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <tuple>
#include <cstdio>
#include <cctype>
#include <cmath>
#include <limits>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace Vivify::BundleConvert {

namespace {

// ---------------------------------------------------------------------------
// Small endian-aware readers over an in-memory buffer.
// ---------------------------------------------------------------------------

class ByteReader {
 public:
  ByteReader(uint8_t const* data, size_t size) : _data(data), _size(size) {}

  bool ok() const { return _ok; }
  size_t position() const { return _pos; }
  size_t remaining() const { return _pos <= _size ? _size - _pos : 0; }

  void seek(size_t pos) {
    if (pos > _size) {
      _ok = false;
      return;
    }
    _pos = pos;
  }

  void align(size_t alignment) {
    if (alignment == 0) return;
    size_t const rem = _pos % alignment;
    if (rem != 0) skip(alignment - rem);
  }

  void skip(size_t count) {
    if (count > remaining()) {
      _ok = false;
      _pos = _size;
      return;
    }
    _pos += count;
  }

  uint8_t u8() {
    if (remaining() < 1) {
      _ok = false;
      return 0;
    }
    return _data[_pos++];
  }

  uint16_t u16be() {
    uint8_t b[2];
    if (!raw(b, 2)) return 0;
    return static_cast<uint16_t>((static_cast<uint16_t>(b[0]) << 8) | b[1]);
  }

  uint32_t u32be() {
    uint8_t b[4];
    if (!raw(b, 4)) return 0;
    return (static_cast<uint32_t>(b[0]) << 24) | (static_cast<uint32_t>(b[1]) << 16) |
           (static_cast<uint32_t>(b[2]) << 8) | static_cast<uint32_t>(b[3]);
  }

  uint64_t u64be() {
    uint8_t b[8];
    if (!raw(b, 8)) return 0;
    uint64_t value = 0;
    for (int i = 0; i < 8; i++) value = (value << 8) | b[i];
    return value;
  }

  // Reads a NUL-terminated string. A missing terminator is a parse failure
  // rather than a silent truncation.
  std::string cstring(size_t maxLength = 4096) {
    std::string out;
    while (out.size() <= maxLength) {
      if (remaining() < 1) {
        _ok = false;
        return out;
      }
      uint8_t const c = _data[_pos++];
      if (c == 0) return out;
      out.push_back(static_cast<char>(c));
    }
    _ok = false;
    return out;
  }

  bool raw(void* dest, size_t count) {
    if (count > remaining()) {
      _ok = false;
      _pos = _size;
      return false;
    }
    std::memcpy(dest, _data + _pos, count);
    _pos += count;
    return true;
  }

 private:
  uint8_t const* _data;
  size_t _size;
  size_t _pos = 0;
  bool _ok = true;
};

uint32_t ReadU32(uint8_t const* p, bool bigEndian) {
  if (bigEndian) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
  }
  return (static_cast<uint32_t>(p[3]) << 24) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[1]) << 8) | static_cast<uint32_t>(p[0]);
}

void WriteU32(uint8_t* p, uint32_t value, bool bigEndian) {
  if (bigEndian) {
    p[0] = static_cast<uint8_t>(value >> 24);
    p[1] = static_cast<uint8_t>(value >> 16);
    p[2] = static_cast<uint8_t>(value >> 8);
    p[3] = static_cast<uint8_t>(value);
  } else {
    p[0] = static_cast<uint8_t>(value);
    p[1] = static_cast<uint8_t>(value >> 8);
    p[2] = static_cast<uint8_t>(value >> 16);
    p[3] = static_cast<uint8_t>(value >> 24);
  }
}

void AppendU16BE(std::vector<uint8_t>& out, uint16_t value) {
  out.push_back(static_cast<uint8_t>(value >> 8));
  out.push_back(static_cast<uint8_t>(value));
}

void AppendU32BE(std::vector<uint8_t>& out, uint32_t value) {
  out.push_back(static_cast<uint8_t>(value >> 24));
  out.push_back(static_cast<uint8_t>(value >> 16));
  out.push_back(static_cast<uint8_t>(value >> 8));
  out.push_back(static_cast<uint8_t>(value));
}

void AppendU64BE(std::vector<uint8_t>& out, uint64_t value) {
  for (int shift = 56; shift >= 0; shift -= 8) {
    out.push_back(static_cast<uint8_t>(value >> shift));
  }
}

void AppendCString(std::vector<uint8_t>& out, std::string const& value) {
  out.insert(out.end(), value.begin(), value.end());
  out.push_back(0);
}

// ---------------------------------------------------------------------------
// LZ4 block decompression (covers both LZ4 and LZ4HC -- same block format).
// ---------------------------------------------------------------------------

bool Lz4DecompressBlock(uint8_t const* src, size_t srcSize, uint8_t* dst, size_t dstSize) {
  size_t sp = 0;
  size_t dp = 0;
  while (sp < srcSize) {
    uint8_t const token = src[sp++];

    size_t literalLength = token >> 4;
    if (literalLength == 15) {
      for (;;) {
        if (sp >= srcSize) return false;
        uint8_t const add = src[sp++];
        literalLength += add;
        if (add != 255) break;
        if (literalLength > dstSize) return false;
      }
    }
    if (literalLength > srcSize - sp) return false;
    if (literalLength > dstSize - dp) return false;
    std::memcpy(dst + dp, src + sp, literalLength);
    sp += literalLength;
    dp += literalLength;

    // The last sequence in a block is literals only and stops here.
    if (sp == srcSize) break;
    if (srcSize - sp < 2) return false;

    size_t const offset = static_cast<size_t>(src[sp]) | (static_cast<size_t>(src[sp + 1]) << 8);
    sp += 2;
    if (offset == 0 || offset > dp) return false;

    size_t matchLength = token & 0x0F;
    if (matchLength == 15) {
      for (;;) {
        if (sp >= srcSize) return false;
        uint8_t const add = src[sp++];
        matchLength += add;
        if (add != 255) break;
        if (matchLength > dstSize) return false;
      }
    }
    matchLength += 4;
    if (matchLength > dstSize - dp) return false;

    // Matches may overlap the bytes they produce, so this must stay a byte
    // copy rather than a memcpy/memmove.
    size_t matchPos = dp - offset;
    for (size_t i = 0; i < matchLength; i++) {
      dst[dp++] = dst[matchPos++];
    }
  }
  return dp == dstSize;
}

// ---------------------------------------------------------------------------
// LZMA1 decompression, following the reference LZMA specification decoder.
// Unity stores 5 property bytes followed by the raw stream, with the
// uncompressed size known from the archive tables rather than from the stream.
// ---------------------------------------------------------------------------

class LzmaDecoder {
 public:
  // props: the 5-byte LZMA property header (lclppb byte + 4-byte dictionary size).
  bool Decode(uint8_t const* props, uint8_t const* src, size_t srcSize, uint8_t* dst, size_t dstSize) {
    uint32_t d = props[0];
    if (d >= 9 * 5 * 5) return false;
    _lc = static_cast<unsigned>(d % 9);
    d /= 9;
    _lp = static_cast<unsigned>(d % 5);
    _pb = static_cast<unsigned>(d / 5);

    _src = src;
    _srcSize = srcSize;
    _srcPos = 0;
    _dst = dst;
    _dstSize = dstSize;
    _dstPos = 0;

    if (!RangeInit()) return false;

    _litProbs.assign(static_cast<size_t>(0x300) << (_lc + _lp), kProbInit);
    _isMatch.assign(kNumStates << kNumPosBitsMax, kProbInit);
    _isRep.assign(kNumStates, kProbInit);
    _isRepG0.assign(kNumStates, kProbInit);
    _isRepG1.assign(kNumStates, kProbInit);
    _isRepG2.assign(kNumStates, kProbInit);
    _isRep0Long.assign(kNumStates << kNumPosBitsMax, kProbInit);
    _posSlot.assign(static_cast<size_t>(kNumLenToPosStates) * (1u << 6), kProbInit);
    _specPos.assign(kNumFullDistances, kProbInit);
    _align.assign(1u << kNumAlignBits, kProbInit);
    _lenDecoder.Reset();
    _repLenDecoder.Reset();

    unsigned state = 0;
    uint32_t rep0 = 0;
    uint32_t rep1 = 0;
    uint32_t rep2 = 0;
    uint32_t rep3 = 0;

    while (_dstPos < _dstSize) {
      unsigned const posState = static_cast<unsigned>(_dstPos) & ((1u << _pb) - 1);
      if (DecodeBit(_isMatch[(state << kNumPosBitsMax) + posState]) == 0) {
        if (!DecodeLiteral(state, rep0)) return false;
        state = state < 4 ? 0 : (state < 10 ? state - 3 : state - 6);
        continue;
      }

      uint32_t len;
      if (DecodeBit(_isRep[state]) != 0) {
        if (_dstPos == 0) return false;
        if (static_cast<uint64_t>(rep0) >= _dstPos) return false;
        if (DecodeBit(_isRepG0[state]) == 0) {
          if (DecodeBit(_isRep0Long[(state << kNumPosBitsMax) + posState]) == 0) {
            state = state < 7 ? 9 : 11;
            _dst[_dstPos] = _dst[_dstPos - rep0 - 1];
            _dstPos++;
            continue;
          }
        } else {
          uint32_t dist;
          if (DecodeBit(_isRepG1[state]) == 0) {
            dist = rep1;
          } else {
            if (DecodeBit(_isRepG2[state]) == 0) {
              dist = rep2;
            } else {
              dist = rep3;
              rep3 = rep2;
            }
            rep2 = rep1;
          }
          rep1 = rep0;
          rep0 = dist;
        }
        if (static_cast<uint64_t>(rep0) >= _dstPos) return false;
        len = _repLenDecoder.Decode(*this, posState);
        state = state < 7 ? 8 : 11;
      } else {
        rep3 = rep2;
        rep2 = rep1;
        rep1 = rep0;
        len = _lenDecoder.Decode(*this, posState);
        state = state < 7 ? 7 : 10;
        rep0 = DecodeDistance(len);
        if (rep0 == 0xFFFFFFFFu) {
          // End-of-stream marker. Only valid if we already produced everything.
          return _dstPos == _dstSize;
        }
        if (static_cast<uint64_t>(rep0) >= _dstPos) return false;
      }

      len += kMatchMinLen;
      if (len > _dstSize - _dstPos) return false;
      size_t matchPos = _dstPos - rep0 - 1;
      for (uint32_t i = 0; i < len; i++) {
        _dst[_dstPos++] = _dst[matchPos++];
      }
      if (_corrupted) return false;
    }
    return !_corrupted && _dstPos == _dstSize;
  }

 private:
  static constexpr unsigned kNumBitModelTotalBits = 11;
  static constexpr unsigned kNumMoveBits = 5;
  static constexpr uint16_t kProbInit = (1u << kNumBitModelTotalBits) / 2;
  static constexpr unsigned kNumPosBitsMax = 4;
  static constexpr unsigned kNumStates = 12;
  static constexpr unsigned kNumLenToPosStates = 4;
  static constexpr unsigned kNumAlignBits = 4;
  static constexpr unsigned kEndPosModelIndex = 14;
  static constexpr unsigned kNumFullDistances = 1u << (kEndPosModelIndex >> 1);
  static constexpr uint32_t kMatchMinLen = 2;
  static constexpr uint32_t kTopValue = 1u << 24;

  uint8_t NextByte() {
    if (_srcPos >= _srcSize) {
      _corrupted = true;
      return 0;
    }
    return _src[_srcPos++];
  }

  bool RangeInit() {
    if (_srcSize < 5) return false;
    if (NextByte() != 0) return false;
    _code = 0;
    _range = 0xFFFFFFFFu;
    for (int i = 0; i < 4; i++) _code = (_code << 8) | NextByte();
    return _code != _range;
  }

  void Normalize() {
    if (_range < kTopValue) {
      _range <<= 8;
      _code = (_code << 8) | NextByte();
    }
  }

  unsigned DecodeBit(uint16_t& prob) {
    uint32_t const bound = (_range >> kNumBitModelTotalBits) * prob;
    unsigned symbol;
    if (_code < bound) {
      prob = static_cast<uint16_t>(prob + (((1u << kNumBitModelTotalBits) - prob) >> kNumMoveBits));
      _range = bound;
      symbol = 0;
    } else {
      prob = static_cast<uint16_t>(prob - (prob >> kNumMoveBits));
      _code -= bound;
      _range -= bound;
      symbol = 1;
    }
    Normalize();
    return symbol;
  }

  uint32_t DecodeDirectBits(unsigned count) {
    uint32_t result = 0;
    do {
      _range >>= 1;
      _code -= _range;
      uint32_t const t = 0u - (_code >> 31);
      _code += _range & t;
      if (_code == _range) _corrupted = true;
      Normalize();
      result <<= 1;
      result += t + 1;
    } while (--count);
    return result;
  }

  uint32_t BitTreeDecode(uint16_t* probs, unsigned numBits) {
    uint32_t m = 1;
    for (unsigned i = 0; i < numBits; i++) m = (m << 1) + DecodeBit(probs[m]);
    return m - (1u << numBits);
  }

  uint32_t BitTreeReverseDecode(uint16_t* probs, unsigned numBits) {
    uint32_t m = 1;
    uint32_t symbol = 0;
    for (unsigned i = 0; i < numBits; i++) {
      unsigned const bit = DecodeBit(probs[m]);
      m = (m << 1) + bit;
      symbol |= static_cast<uint32_t>(bit) << i;
    }
    return symbol;
  }

  struct LenDecoder {
    uint16_t choice = kProbInit;
    uint16_t choice2 = kProbInit;
    uint16_t low[1u << kNumPosBitsMax][8];
    uint16_t mid[1u << kNumPosBitsMax][8];
    uint16_t high[256];

    void Reset() {
      choice = kProbInit;
      choice2 = kProbInit;
      for (auto& row : low) std::fill(std::begin(row), std::end(row), kProbInit);
      for (auto& row : mid) std::fill(std::begin(row), std::end(row), kProbInit);
      std::fill(std::begin(high), std::end(high), kProbInit);
    }

    uint32_t Decode(LzmaDecoder& rc, unsigned posState) {
      if (rc.DecodeBit(choice) == 0) return rc.BitTreeDecode(low[posState], 3);
      if (rc.DecodeBit(choice2) == 0) return 8 + rc.BitTreeDecode(mid[posState], 3);
      return 16 + rc.BitTreeDecode(high, 8);
    }
  };

  bool DecodeLiteral(unsigned state, uint32_t rep0) {
    if (_dstPos >= _dstSize) return false;
    unsigned prevByte = _dstPos > 0 ? _dst[_dstPos - 1] : 0;
    size_t const litState =
        ((_dstPos & ((1u << _lp) - 1)) << _lc) + (prevByte >> (8 - _lc));
    uint16_t* probs = _litProbs.data() + (static_cast<size_t>(0x300) * litState);

    unsigned symbol = 1;
    if (state >= 7) {
      if (static_cast<uint64_t>(rep0) + 1 > _dstPos) return false;
      unsigned matchByte = _dst[_dstPos - rep0 - 1];
      do {
        unsigned const matchBit = (matchByte >> 7) & 1;
        matchByte = static_cast<unsigned>(matchByte << 1) & 0xFF;
        unsigned const bit = DecodeBit(probs[((1 + matchBit) << 8) + symbol]);
        symbol = (symbol << 1) | bit;
        if (matchBit != bit) break;
      } while (symbol < 0x100);
    }
    while (symbol < 0x100) symbol = (symbol << 1) | DecodeBit(probs[symbol]);
    _dst[_dstPos++] = static_cast<uint8_t>(symbol);
    return !_corrupted;
  }

  uint32_t DecodeDistance(uint32_t len) {
    unsigned lenState = len < kNumLenToPosStates ? static_cast<unsigned>(len) : kNumLenToPosStates - 1;
    uint32_t const posSlot = BitTreeDecode(_posSlot.data() + (static_cast<size_t>(lenState) << 6), 6);
    if (posSlot < 4) return posSlot;

    unsigned const numDirectBits = static_cast<unsigned>((posSlot >> 1) - 1);
    uint32_t dist = (2 | (posSlot & 1)) << numDirectBits;
    if (posSlot < kEndPosModelIndex) {
      dist += BitTreeReverseDecode(_specPos.data() + dist - posSlot, numDirectBits);
    } else {
      dist += DecodeDirectBits(numDirectBits - kNumAlignBits) << kNumAlignBits;
      dist += BitTreeReverseDecode(_align.data(), kNumAlignBits);
    }
    return dist;
  }

  uint8_t const* _src = nullptr;
  size_t _srcSize = 0;
  size_t _srcPos = 0;
  uint8_t* _dst = nullptr;
  size_t _dstSize = 0;
  size_t _dstPos = 0;

  uint32_t _range = 0;
  uint32_t _code = 0;
  bool _corrupted = false;

  unsigned _lc = 0;
  unsigned _lp = 0;
  unsigned _pb = 0;

  std::vector<uint16_t> _litProbs;
  std::vector<uint16_t> _isMatch;
  std::vector<uint16_t> _isRep;
  std::vector<uint16_t> _isRepG0;
  std::vector<uint16_t> _isRepG1;
  std::vector<uint16_t> _isRepG2;
  std::vector<uint16_t> _isRep0Long;
  std::vector<uint16_t> _posSlot;
  std::vector<uint16_t> _specPos;
  std::vector<uint16_t> _align;
  LenDecoder _lenDecoder;
  LenDecoder _repLenDecoder;
};

// ---------------------------------------------------------------------------
// UnityFS archive structures.
// ---------------------------------------------------------------------------

// Archive-level flag bits (UnityFS header "flags" field).
constexpr uint32_t kArchiveCompressionMask = 0x3F;
constexpr uint32_t kArchiveBlocksAndDirectoryInfoCombined = 0x40;
constexpr uint32_t kArchiveBlocksInfoAtTheEnd = 0x80;
constexpr uint32_t kArchiveBlockInfoNeedPaddingAtStart = 0x200;

// Compression ids shared by the archive header and per-block flags.
constexpr uint32_t kCompressionNone = 0;
constexpr uint32_t kCompressionLzma = 1;
constexpr uint32_t kCompressionLz4 = 2;
constexpr uint32_t kCompressionLz4Hc = 3;
constexpr uint32_t kCompressionLzham = 4;

// Blocks we emit when repacking. Matches Unity's own chunk size.
constexpr uint32_t kOutputBlockSize = 128 * 1024;

// A bundle bigger than this is refused rather than risking an allocation that
// takes the game down. Vivify bundles are a few hundred MB at the very most.
constexpr uint64_t kMaxUncompressedBytes = 2ull * 1024 * 1024 * 1024;

// The blocks/directory table is a few KB in a real bundle (one 10-byte record
// per 128 KB block plus one short path per node). Its uncompressed size is
// read from the header and allocated before anything else is checked, so it
// gets its own, much smaller ceiling: a 1.4 KB file claiming 1.6 GB here used
// to take the game down before the conversion could fail.
constexpr uint64_t kMaxBlocksInfoBytes = 64ull * 1024 * 1024;

// How far each codec can expand its input. LZ4 tops out just under 255:1
// (a run is coded as 255-length bytes), so a header claiming more is corrupt
// or hostile and is refused before the allocation. LZMA has no practical
// ceiling (long zero runs in real bundles compress past 1000:1), so it is
// only held to the absolute limits above.
bool PlausibleExpansion(uint32_t compression, uint64_t compressedSize, uint64_t uncompressedSize) {
  switch (compression) {
    case kCompressionNone:
      return compressedSize == uncompressedSize;
    case kCompressionLz4:
    case kCompressionLz4Hc:
      return uncompressedSize <= compressedSize * 256 + 64;
    default:
      // Unsupported codecs fail later with UnsupportedCompression, which is
      // the more useful message; their sizes are never allocated from.
      return true;
  }
}

struct StorageBlock {
  uint32_t uncompressedSize = 0;
  uint32_t compressedSize = 0;
  uint16_t flags = 0;
};

struct DirectoryNode {
  uint64_t offset = 0;
  uint64_t size = 0;
  uint32_t flags = 0;
  std::string path;
};

struct ArchiveHeader {
  std::string signature;
  uint32_t version = 0;
  std::string unityVersion;
  std::string unityRevision;
  uint64_t size = 0;
  uint32_t compressedBlocksInfoSize = 0;
  uint32_t uncompressedBlocksInfoSize = 0;
  uint32_t flags = 0;
  // Offset of the first storage block within the file.
  uint64_t blocksStart = 0;
};

bool Decompress(uint32_t compression, uint8_t const* src, size_t srcSize, uint8_t* dst, size_t dstSize,
                Status& outStatus) {
  switch (compression) {
    case kCompressionNone:
      if (srcSize != dstSize) {
        outStatus = Status::Corrupt;
        return false;
      }
      if (dstSize) std::memcpy(dst, src, dstSize);
      return true;
    case kCompressionLz4:
    case kCompressionLz4Hc:
      if (!Lz4DecompressBlock(src, srcSize, dst, dstSize)) {
        outStatus = Status::Corrupt;
        return false;
      }
      return true;
    case kCompressionLzma: {
      if (srcSize < 5) {
        outStatus = Status::Corrupt;
        return false;
      }
      LzmaDecoder decoder;
      if (!decoder.Decode(src, src + 5, srcSize - 5, dst, dstSize)) {
        outStatus = Status::Corrupt;
        return false;
      }
      return true;
    }
    case kCompressionLzham:
    default:
      // LZHAM is legal in the format but Unity has not produced it for years,
      // and shipping a decoder for it would be dead weight.
      outStatus = Status::UnsupportedCompression;
      return false;
  }
}

// Seeking reader over the source bundle. Blocks are pulled in one at a time so
// the compressed archive is never resident alongside the expanded one -- on a
// large bundle that halves peak memory, which matters when this runs on device
// next to the game.
class FileSource {
 public:
  bool Open(std::string const& path, Result& result) {
    std::error_code ec;
    auto const view = PackedCache::Get(Utf8Path(path));
    if (!view) {
      result.status = Status::SourceUnreadable;
      result.message = "could not stat '" + path + "'";
      return false;
    }
    _stream.open(Utf8Path(view->path), std::ios::binary);
    if (!_stream.is_open()) {
      result.status = Status::SourceUnreadable;
      result.message = "could not open '" + path + "'";
      return false;
    }
    _size = view->size; _base=view->offset;
    return true;
  }

  uint64_t size() const { return _size; }

  bool ReadAt(uint64_t offset, size_t count, std::vector<uint8_t>& out) {
    if (offset > _size || _size - offset < count) return false;
    out.resize(count);
    if (count == 0) return true;
    _stream.clear();
    _stream.seekg(static_cast<std::streamoff>(_base+offset), std::ios::beg);
    if (!_stream) return false;
    return static_cast<bool>(_stream.read(reinterpret_cast<char*>(out.data()),
                                          static_cast<std::streamsize>(count)));
  }

 private:
  std::ifstream _stream;
  uint64_t _size = 0, _base=0;
};

// Largest fixed archive header we will ever need to inspect: signature, version,
// two version strings, three sizes and the flags, plus the version-7 alignment.
constexpr size_t kMaxHeaderScan = 512;

// Parses the archive header and the (possibly compressed) blocks/directory
// table. Leaves header.blocksStart pointing at the first storage block.
bool ParseArchive(FileSource& source, ArchiveHeader& header, std::vector<StorageBlock>& blocks,
                  std::vector<DirectoryNode>& nodes, Result& result) {
  std::vector<uint8_t> head;
  if (!source.ReadAt(0, static_cast<size_t>(std::min<uint64_t>(source.size(), kMaxHeaderScan)), head)) {
    result.status = Status::SourceUnreadable;
    result.message = "could not read the archive header";
    return false;
  }
  ByteReader reader(head.data(), head.size());
  header.signature = reader.cstring(32);
  if (!reader.ok()) {
    result.status = Status::NotAUnityBundle;
    result.message = "file does not start with a Unity archive signature";
    return false;
  }
  if (header.signature != "UnityFS") {
    // The signature came from an arbitrary file, so scrub it before it reaches
    // a log line.
    std::string printable;
    for (char c : header.signature) {
      printable.push_back(c >= 0x20 && c < 0x7F ? c : '?');
    }
    result.status = Status::NotAUnityBundle;
    result.message = "unsupported archive signature '" + printable + "' (only UnityFS is handled)";
    return false;
  }
  header.version = reader.u32be();
  header.unityVersion = reader.cstring(64);
  header.unityRevision = reader.cstring(64);
  header.size = reader.u64be();
  header.compressedBlocksInfoSize = reader.u32be();
  header.uncompressedBlocksInfoSize = reader.u32be();
  header.flags = reader.u32be();
  if (!reader.ok()) {
    result.status = Status::Corrupt;
    result.message = "truncated UnityFS header";
    return false;
  }
  if (header.version >= 7) reader.align(16);

  if (header.uncompressedBlocksInfoSize == 0 || header.uncompressedBlocksInfoSize > kMaxBlocksInfoBytes ||
      !PlausibleExpansion(header.flags & kArchiveCompressionMask, header.compressedBlocksInfoSize,
                          header.uncompressedBlocksInfoSize)) {
    result.status = Status::Corrupt;
    result.message = "implausible blocks-info size";
    return false;
  }

  // Position just past the fixed header (and its version-7 padding) -- where
  // the blocks-info sits in the common layout, and where the storage blocks
  // start when the table is stored at the end instead.
  uint64_t const afterHeader = reader.position();

  uint64_t blocksInfoOffset;
  if ((header.flags & kArchiveBlocksInfoAtTheEnd) != 0) {
    if (source.size() < header.compressedBlocksInfoSize) {
      result.status = Status::Corrupt;
      result.message = "blocks-info claims to sit past the end of the file";
      return false;
    }
    blocksInfoOffset = source.size() - header.compressedBlocksInfoSize;
    header.blocksStart = afterHeader;
  } else {
    blocksInfoOffset = afterHeader;
    header.blocksStart = afterHeader + header.compressedBlocksInfoSize;
  }
  if ((header.flags & kArchiveBlockInfoNeedPaddingAtStart) != 0) {
    header.blocksStart += (16 - (header.blocksStart % 16)) % 16;
  }

  std::vector<uint8_t> blocksInfoRaw;
  if (!source.ReadAt(blocksInfoOffset, header.compressedBlocksInfoSize, blocksInfoRaw)) {
    result.status = Status::Corrupt;
    result.message = "blocks-info is out of bounds";
    return false;
  }

  std::vector<uint8_t> blocksInfo(header.uncompressedBlocksInfoSize);
  Status failure = Status::Corrupt;
  if (!Decompress(header.flags & kArchiveCompressionMask, blocksInfoRaw.data(), blocksInfoRaw.size(),
                  blocksInfo.data(), blocksInfo.size(), failure)) {
    result.status = failure;
    result.message = failure == Status::UnsupportedCompression
                         ? "blocks-info uses compression id " +
                               std::to_string(header.flags & kArchiveCompressionMask) + ", which is not supported"
                         : "blocks-info failed to decompress";
    return false;
  }

  ByteReader info(blocksInfo.data(), blocksInfo.size());
  info.skip(16);  // uncompressed data hash
  uint32_t const blockCount = info.u32be();
  if (!info.ok() || blockCount > (1u << 22)) {
    result.status = Status::Corrupt;
    result.message = "implausible storage block count";
    return false;
  }
  blocks.resize(blockCount);
  for (uint32_t i = 0; i < blockCount; i++) {
    blocks[i].uncompressedSize = info.u32be();
    blocks[i].compressedSize = info.u32be();
    blocks[i].flags = info.u16be();
  }
  uint32_t const nodeCount = info.u32be();
  if (!info.ok() || nodeCount > (1u << 20)) {
    result.status = Status::Corrupt;
    result.message = "implausible directory node count";
    return false;
  }
  nodes.resize(nodeCount);
  for (uint32_t i = 0; i < nodeCount; i++) {
    nodes[i].offset = info.u64be();
    nodes[i].size = info.u64be();
    nodes[i].flags = info.u32be();
    nodes[i].path = info.cstring();
  }
  if (!info.ok()) {
    result.status = Status::Corrupt;
    result.message = "truncated blocks/directory table";
    return false;
  }
  return true;
}

bool ReadBlocks(FileSource& source, ArchiveHeader const& header,
                std::vector<StorageBlock> const& blocks, std::vector<uint8_t>& out, Result& result) {
  uint64_t total = 0;
  uint64_t compressedTotal = 0;
  for (auto const& block : blocks) {
    // Checked here, before `out` is sized from these numbers: a table that
    // claims more data than the file holds, or an expansion no codec can
    // produce, is refused instead of allocated.
    if (!PlausibleExpansion(block.flags & kArchiveCompressionMask, block.compressedSize, block.uncompressedSize)) {
      result.status = Status::Corrupt;
      result.message = "a storage block claims an impossible compression ratio";
      return false;
    }
    total += block.uncompressedSize;
    compressedTotal += block.compressedSize;
  }
  if (header.blocksStart > source.size() || compressedTotal > source.size() - header.blocksStart) {
    result.status = Status::Corrupt;
    result.message = "storage blocks run past the end of the file";
    return false;
  }
  if (total == 0 || total > kMaxUncompressedBytes) {
    result.status = total == 0 ? Status::Corrupt : Status::OutOfMemory;
    result.message = total == 0 ? "archive contains no data" : "uncompressed archive exceeds the 2 GiB limit";
    return false;
  }
  out.resize(static_cast<size_t>(total));

  uint64_t srcOffset = header.blocksStart;
  size_t dstOffset = 0;
  std::vector<uint8_t> compressed;
  for (auto const& block : blocks) {
    if (!source.ReadAt(srcOffset, block.compressedSize, compressed)) {
      result.status = Status::Corrupt;
      result.message = "storage block runs past the end of the file";
      return false;
    }
    Status failure = Status::Corrupt;
    if (!Decompress(block.flags & kArchiveCompressionMask, compressed.data(), compressed.size(),
                    out.data() + dstOffset, block.uncompressedSize, failure)) {
      result.status = failure;
      result.message = failure == Status::UnsupportedCompression
                           ? "a storage block uses compression id " +
                                 std::to_string(block.flags & kArchiveCompressionMask) + ", which is not supported"
                           : "a storage block failed to decompress";
      return false;
    }
    srcOffset += block.compressedSize;
    dstOffset += block.uncompressedSize;
  }
  return true;
}

// ---------------------------------------------------------------------------
// SerializedFile target-platform patching.
// ---------------------------------------------------------------------------

struct TargetPlatformField {
  bool found = false;
  size_t offset = 0;   // absolute offset of the int32 within `data`
  bool bigEndian = false;
  int32_t value = 0;
};

// Locates m_TargetPlatform in the SerializedFile that starts at `base`.
// Layout per the SerializedFile header:
//   u32be metadataSize, u32be fileSize, u32be version, u32be dataOffset
//   [version >= 9]  u8 endianness + 3 reserved bytes
//   [version >= 22] u32be metadataSize, u64be fileSize, u64be dataOffset, u64be unknown
//   [version >= 7]  cstring unityVersion
//   [version >= 8]  int32 m_TargetPlatform      <- in the file's own endianness
TargetPlatformField FindTargetPlatform(uint8_t const* data, size_t dataSize, size_t base, uint64_t nodeSize) {
  TargetPlatformField field;
  if (base >= dataSize) return field;
  size_t const available = std::min<uint64_t>(nodeSize, dataSize - base);
  if (available < 32) return field;

  ByteReader reader(data + base, static_cast<size_t>(available));
  uint64_t metadataSize = reader.u32be();
  uint64_t fileSize = reader.u32be();
  uint32_t const version = reader.u32be();
  uint64_t dataOffset = reader.u32be();
  if (!reader.ok() || version < 8 || version > 100) return field;

  bool bigEndian = true;
  if (version >= 9) {
    bigEndian = reader.u8() != 0;
    reader.skip(3);
  }
  if (version >= 22) {
    metadataSize = reader.u32be();
    fileSize = reader.u64be();
    dataOffset = reader.u64be();
    reader.skip(8);  // reserved
  }
  if (!reader.ok()) return field;

  // Bundles also carry raw payload nodes (.resS/.resource streams). Those are
  // not serialized files and must not be "patched"; a serialized file always
  // describes its own extent consistently, which raw data effectively never
  // does by chance.
  if (fileSize == 0 || fileSize > nodeSize) return field;
  if (dataOffset == 0 || dataOffset > fileSize) return field;
  if (metadataSize == 0 || metadataSize > fileSize) return field;
  if (version >= 7) {
    std::string const unityVersion = reader.cstring(64);
    if (!reader.ok() || unityVersion.empty()) return field;
  }
  size_t const fieldOffset = reader.position();
  if (!reader.ok() || available - fieldOffset < 4) return field;

  field.found = true;
  field.offset = base + fieldOffset;
  field.bigEndian = bigEndian;
  field.value = static_cast<int32_t>(ReadU32(data + field.offset, bigEndian));
  return field;
}

// ---------------------------------------------------------------------------
// Repacking.
// ---------------------------------------------------------------------------

// Replaces one directory node's contents inside an unpacked archive.
//
// A node whose length changes moves every node stored after it, and the
// directory table records absolute offsets into the unpacked data, so both the
// bytes and the table have to be rebuilt together. This is the outer half of
// conversion step 4: RewriteSerializedFile fixes the object offsets inside one
// file, and this fixes the node offsets around it.
//
// The gap that preceded each node in the original is preserved, so replacing a
// node with exactly the bytes it already had reproduces the buffer it started
// as.
bool ReplaceNodeData(std::vector<DirectoryNode>& nodes, std::vector<uint8_t>& data,
                     size_t nodeIndex, std::vector<uint8_t> const& replacement) {
  if (nodeIndex >= nodes.size()) return false;

  std::vector<size_t> order(nodes.size());
  for (size_t i = 0; i < order.size(); i++) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&nodes](size_t a, size_t b) {
    return nodes[a].offset < nodes[b].offset;
  });

  std::vector<uint8_t> rebuilt;
  uint64_t previousEnd = 0;
  for (size_t index : order) {
    DirectoryNode& node = nodes[index];
    if (node.offset < previousEnd) return false;  // overlapping nodes: refuse rather than guess
    if (node.offset > data.size() || node.size > data.size() - node.offset) return false;

    uint64_t const gap = node.offset - previousEnd;
    previousEnd = node.offset + node.size;
    rebuilt.insert(rebuilt.end(), static_cast<size_t>(gap), 0);

    uint8_t const* source = data.data() + node.offset;
    size_t const sourceSize = static_cast<size_t>(node.size);
    node.offset = rebuilt.size();
    if (index == nodeIndex) {
      node.size = replacement.size();
      rebuilt.insert(rebuilt.end(), replacement.begin(), replacement.end());
    } else {
      rebuilt.insert(rebuilt.end(), source, source + sourceSize);
    }
  }

  // Anything past the last node -- Unity does not write it, but a bundle is
  // untrusted input -- is carried over rather than dropped.
  if (previousEnd < data.size()) {
    rebuilt.insert(rebuilt.end(), data.begin() + static_cast<long>(previousEnd), data.end());
  }

  data = std::move(rebuilt);
  return true;
}

bool WriteConverted(std::string const& destPath, ArchiveHeader const& header,
                    std::vector<DirectoryNode> const& nodes, std::vector<uint8_t> const& data, Result& result) {
  // Blocks/directory table for the uncompressed output.
  std::vector<uint8_t> blocksInfo;
  blocksInfo.insert(blocksInfo.end(), 16, 0);  // hash: Unity does not verify this for uncompressed archives

  uint64_t remaining = data.size();
  uint32_t blockCount = static_cast<uint32_t>((remaining + kOutputBlockSize - 1) / kOutputBlockSize);
  AppendU32BE(blocksInfo, blockCount);
  while (remaining > 0) {
    uint32_t const chunk = static_cast<uint32_t>(std::min<uint64_t>(remaining, kOutputBlockSize));
    AppendU32BE(blocksInfo, chunk);  // uncompressed size
    AppendU32BE(blocksInfo, chunk);  // compressed size (identical: stored)
    AppendU16BE(blocksInfo, static_cast<uint16_t>(kCompressionNone));
    remaining -= chunk;
  }

  AppendU32BE(blocksInfo, static_cast<uint32_t>(nodes.size()));
  for (auto const& node : nodes) {
    AppendU64BE(blocksInfo, node.offset);
    AppendU64BE(blocksInfo, node.size);
    AppendU32BE(blocksInfo, node.flags);
    AppendCString(blocksInfo, node.path);
  }

  // Header. Compression is cleared, the table is stored up front, and no
  // padding flag is set, so the reader path stays the simplest one Unity has.
  uint32_t const outFlags = kArchiveBlocksAndDirectoryInfoCombined;

  std::vector<uint8_t> out;
  AppendCString(out, "UnityFS");
  AppendU32BE(out, header.version);
  AppendCString(out, header.unityVersion);
  AppendCString(out, header.unityRevision);
  size_t const sizeFieldOffset = out.size();
  AppendU64BE(out, 0);  // patched below once the total is known
  AppendU32BE(out, static_cast<uint32_t>(blocksInfo.size()));
  AppendU32BE(out, static_cast<uint32_t>(blocksInfo.size()));
  AppendU32BE(out, outFlags);
  if (header.version >= 7) {
    while (out.size() % 16 != 0) out.push_back(0);
  }
  out.insert(out.end(), blocksInfo.begin(), blocksInfo.end());

  uint64_t const totalSize = static_cast<uint64_t>(out.size()) + data.size();
  for (int i = 0; i < 8; i++) {
    out[sizeFieldOffset + i] = static_cast<uint8_t>(totalSize >> (56 - 8 * i));
  }

  if(auto key=PackedCache::Logical(Utf8Path(destPath))) {
    if(!PackedCache::Append(*key,totalSize,[&](std::ostream& os){
      os.write(reinterpret_cast<char const*>(out.data()),static_cast<std::streamsize>(out.size()));
      os.write(reinterpret_cast<char const*>(data.data()),static_cast<std::streamsize>(data.size()));
      return os.good();
    })) {result.status=Status::DestUnwritable;result.message="packed cache write failed";return false;}
    result.outputBytes=totalSize;return true;
  }
  std::error_code ec;
  auto const parent = Utf8Path(destPath).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent, ec);

  // Write to a scratch name and rename into place, so a conversion that is cut
  // short (the game is closed, the device runs out of space) can never leave a
  // truncated file that a later run would treat as a finished, cached bundle.
  std::string const tempPath = destPath + ".part";
  ec.clear();
  std::filesystem::remove(Utf8Path(tempPath), ec);

  {
    std::ofstream os(Utf8Path(tempPath), std::ios::binary | std::ios::trunc);
    if (!os.is_open()) {
      result.status = Status::DestUnwritable;
      result.message = "could not open '" + tempPath + "' for writing";
      return false;
    }
    os.write(reinterpret_cast<char const*>(out.data()), static_cast<std::streamsize>(out.size()));
    os.write(reinterpret_cast<char const*>(data.data()), static_cast<std::streamsize>(data.size()));
    os.flush();
    if (!os.good()) {
      os.close();
      ec.clear();
      std::filesystem::remove(Utf8Path(tempPath), ec);
      result.status = Status::DestUnwritable;
      result.message = "write to '" + tempPath + "' failed (out of space?)";
      return false;
    }
  }

  ec.clear();
  std::filesystem::rename(Utf8Path(tempPath), Utf8Path(destPath), ec);
  if (ec) {
    ec.clear();
    std::filesystem::remove(Utf8Path(tempPath), ec);
    result.status = Status::DestUnwritable;
    result.message = "could not move the converted bundle into '" + destPath + "'";
    return false;
  }
  result.outputBytes = totalSize;
  return true;
}

// Shared front half of ConvertToAndroid/NeedsAndroidConversion: read, unpack,
// and locate every SerializedFile's target-platform field.
bool LoadAndScan(std::string const& sourcePath, ArchiveHeader& header, std::vector<DirectoryNode>& nodes,
                 std::vector<uint8_t>& data, std::vector<TargetPlatformField>& fields, Result& result) {
  FileSource source;
  if (!source.Open(sourcePath, result)) return false;

  std::vector<StorageBlock> blocks;
  if (!ParseArchive(source, header, blocks, nodes, result)) return false;
  if (!ReadBlocks(source, header, blocks, data, result)) return false;

  for (auto const& node : nodes) {
    if (node.offset > data.size() || data.size() - node.offset < node.size) continue;
    auto field = FindTargetPlatform(data.data(), data.size(), static_cast<size_t>(node.offset), node.size);
    if (field.found) fields.push_back(field);
  }
  result.serializedFilesSeen = static_cast<int>(fields.size());
  if (fields.empty()) {
    result.status = Status::Corrupt;
    result.message = "no SerializedFile headers found inside the archive";
    return false;
  }
  for (auto const& field : fields) {
    if (field.value != kBuildTargetAndroid) {
      result.sourcePlatform = BuildTargetName(field.value);
      break;
    }
  }
  if (result.sourcePlatform.empty()) result.sourcePlatform = BuildTargetName(kBuildTargetAndroid);
  return true;
}

}  // namespace

std::string_view StatusText(Status status) {
  switch (status) {
    case Status::Success: return "converted";
    case Status::AlreadyAndroid: return "already an Android bundle";
    case Status::SourceUnreadable: return "source bundle unreadable";
    case Status::NotAUnityBundle: return "not a UnityFS asset bundle";
    case Status::UnsupportedCompression: return "unsupported bundle compression";
    case Status::Corrupt: return "bundle structure could not be parsed";
    case Status::DestUnwritable: return "could not write the converted bundle";
    case Status::OutOfMemory: return "bundle too large to convert on device";
  }
  return "unknown";
}

std::string BuildTargetName(int32_t target) {
  switch (target) {
    case kBuildTargetStandaloneOSX: return "StandaloneOSX";
    case kBuildTargetStandaloneWindows: return "StandaloneWindows";
    case kBuildTargetiOS: return "iOS";
    case kBuildTargetAndroid: return "Android";
    case kBuildTargetStandaloneWindows64: return "StandaloneWindows64";
    case kBuildTargetWebGL: return "WebGL";
    case kBuildTargetStandaloneLinux64: return "StandaloneLinux64";
    default: return "BuildTarget(" + std::to_string(target) + ")";
  }
}

bool IsUnityBundleFile(std::string const& path) {
  auto v=PackedCache::Get(Utf8Path(path));if(!v||v->size<8)return false;
  std::ifstream in(Utf8Path(v->path), std::ios::binary);in.seekg(static_cast<std::streamoff>(v->offset));
  if (!in.is_open()) return false;
  char signature[8] = {};
  if (!in.read(signature, sizeof(signature))) return false;
  return std::memcmp(signature, "UnityFS\0", sizeof(signature)) == 0;
}

namespace {

// True for a ShaderGpuProgramType that carries DirectX bytecode.
//
// Every DirectX stage is offered to the translator rather than filtered by
// stage here. Which stages it can actually handle is its own business and it
// says so by name -- a hull program comes back with "tessellation programs are
// not translated" -- and keeping the decision in one place stops this list
// drifting out of step with what the translator grew to support.
bool IsTranslatableDirectXProgram(int32_t programType) {
  switch (programType) {
    case SerializedFileParse::kGpuProgramDX11VertexSM40:
    case SerializedFileParse::kGpuProgramDX11VertexSM50:
    case SerializedFileParse::kGpuProgramDX11PixelSM40:
    case SerializedFileParse::kGpuProgramDX11PixelSM50:
    case SerializedFileParse::kGpuProgramDX11GeometrySM40:
    case SerializedFileParse::kGpuProgramDX11GeometrySM50:
    case SerializedFileParse::kGpuProgramDX11HullSM50:
    case SerializedFileParse::kGpuProgramDX11DomainSM50:
      return true;
    default:
      return false;
  }
}

// Translates one shader's programs in place. Returns false, with a reason, if
// any program in it could not be translated: a shader is converted whole or
// not at all, because a program store holding half GLSL and half DirectX would
// leave Unity picking whichever it found first.
bool TranslateShaderPrograms(std::vector<SerializedFileParse::ShaderSubProgram>& programs,
                             int& programsTranslated, std::string& reason) {
  int translated = 0;
  for (auto& program : programs) {
    if (SerializedFileParse::GpuProgramIsGlslSource(program.programType)) continue;
    if (!IsTranslatableDirectXProgram(program.programType)) {
      reason = "carries a " + std::string(SerializedFileParse::GpuProgramTypeName(program.programType)) +
               " program, which is not DirectX bytecode";
      return false;
    }
    auto const result = Vivify::Dxbc::TranslateDxbcToGlsl(
        program.code.empty() ? nullptr : program.code.data(), program.code.size());
    if (!result.ok) {
      reason = result.error;
      return false;
    }
    program.code.assign(result.source.begin(), result.source.end());
    // Unity's GLES program types do not distinguish vertex from fragment; which
    // stage a program is comes from the sub-program list that points at its
    // blob index, and those are left exactly where they were.
    program.programType = SerializedFileParse::kGpuProgramGLES3;
    // The statistics block describes register and instruction counts for a
    // program that no longer exists. Unity does not need it to link a GLES
    // shader, and leaving DirectX numbers in it would be a lie in the one place
    // a reader would go looking.
    program.stats.assign(program.stats.size(), 0u);
    translated++;
  }
  if (translated == 0) {
    reason = "has no DirectX programs to translate";
    return false;
  }
  programsTranslated += translated;
  return true;
}


// ---------------------------------------------------------------------------
// Conversion through m_ParsedForm
//
// Translating each program's bytecode is only half of converting a shader.
// Unity decides what runs from m_ParsedForm, not from the store: every pass
// lists its keyword variants per stage, each naming a store entry and the
// ShaderGpuProgramType of the program there. Unity keeps only the entries whose
// type its renderer can run, so a store full of GLSL behind a program list that
// still says "Direct3D 11" is a shader with no programs at all on a Quest --
// isSupported = false, which is what every converted shader reported.
//
// GLES also does not take stages one at a time the way D3D does. Unity stores a
// GLES variant as one GLSL source holding every stage between #ifdef VERTEX /
// #ifdef FRAGMENT / #ifdef GEOMETRY sections and compiles it into a linked
// program; the vertex entry carries that source. So each vertex variant is
// linked here with the fragment (and geometry) variant Unity would pair it
// with, and the same linked source is written to every stage's entry, so
// whichever entry Unity reads a GLES program from holds a complete one.
//
// Everything is emitted for multiview (see Dxbc::GlslOptions::multiview): the
// Quest renders both eyes in one pass, and a program that does not declare two
// views cannot draw into that framebuffer at all.
// ---------------------------------------------------------------------------

struct VariantKey {
  int32_t subShader, pass;
  bool player;
  int32_t list;
  bool operator<(VariantKey const& o) const {
    return std::tie(subShader, pass, player, list) < std::tie(o.subShader, o.pass, o.player, o.list);
  }
};

int32_t GlesProgramTypeForVersion(int version) {
  if (version >= 320) return SerializedFileParse::kGpuProgramGLES31AEP;
  if (version >= 310) return SerializedFileParse::kGpuProgramGLES31;
  return SerializedFileParse::kGpuProgramGLES3;
}

bool IsDirectXProgramType(int32_t type) {
  return type >= SerializedFileParse::kGpuProgramDX11VertexSM40 &&
         type <= SerializedFileParse::kGpuProgramDX11DomainSM50;
}

// How well a candidate's keyword set matches the one wanted: every shared
// keyword counts for it, every keyword only one side has counts against it.
int KeywordMatchScore(std::vector<uint16_t> const& want, std::vector<uint16_t> const& have) {
  int score = 0;
  for (uint16_t k : want) {
    score += std::find(have.begin(), have.end(), k) != have.end() ? 4 : -1;
  }
  for (uint16_t k : have) {
    if (std::find(want.begin(), want.end(), k) == want.end()) score -= 2;
  }
  return score;
}

SerializedFileParse::ParsedProgramRef const* BestMatch(
    std::vector<SerializedFileParse::ParsedProgramRef const*> const& candidates,
    SerializedFileParse::ParsedProgramRef const& to) {
  SerializedFileParse::ParsedProgramRef const* best = nullptr;
  int bestScore = 0;
  for (auto const* candidate : candidates) {
    int score = KeywordMatchScore(to.keywordIndices, candidate->keywordIndices);
    if (candidate->hardwareTier != to.hardwareTier) score -= 1;
    if (best == nullptr || score > bestScore) {
      best = candidate;
      bestScore = score;
    }
  }
  return best;
}

// Replaces a translated stage's "#version N es" line with the version the
// whole program links at. GLSL ES will not link stages of different versions.
std::string WithVersion(std::string const& source, int version) {
  size_t const end = source.find('\n');
  if (source.rfind("#version ", 0) != 0 || end == std::string::npos) return source;
  return "#version " + std::to_string(version) + " es" + source.substr(end);
}

// Inserts declarations after a stage's preamble (#version, #extension,
// layout(num_views), precision), where GLSL ES allows them.
std::string InsertDeclarations(std::string const& source, std::string const& declarations) {
  if (declarations.empty()) return source;
  size_t at = source.find("precision highp int;\n");
  if (at != std::string::npos) {
    at += std::string("precision highp int;\n").size();
  } else {
    at = source.find('\n');
    at = at == std::string::npos ? source.size() : at + 1;
  }
  return source.substr(0, at) + declarations + source.substr(at);
}

// Every "<qualifiers>in vec4 vs_X/gs_X;" a stage declares, with qualifiers.
std::map<std::string, std::string> DeclaredVaryings(std::string const& source, std::string const& storage) {
  std::map<std::string, std::string> out;
  for (char const* prefix : {"vs_", "gs_"}) {
    size_t pos = 0;
    std::string const needle = storage + " vec4 " + prefix;
    while ((pos = source.find(needle, pos)) != std::string::npos) {
      size_t const lineStart = source.rfind('\n', pos);
      size_t const begin = lineStart == std::string::npos ? 0 : lineStart + 1;
      size_t const nameStart = pos + needle.size() - 3;  // at "vs_" or "gs_"
      size_t const nameEnd = source.find(';', nameStart);
      if (nameEnd == std::string::npos) break;
      // Only a whole declaration line counts, not a use of the name.
      if (source.find('\n', begin) > nameEnd) {
        out[source.substr(nameStart, nameEnd - nameStart)] = source.substr(begin, pos - begin);
      }
      pos = nameEnd;
    }
  }
  return out;
}

// Links a vertex, a fragment and (optionally) a geometry stage into the single
// source Unity stores for a GLES variant.
//
// Two things GLSL ES checks at link time that stages translated one at a time
// cannot know about each other: an interpolation qualifier on a varying must
// match on both sides, and every varying the next stage reads must be written
// by the one before it. A fragment's `flat`/`centroid` is copied onto the
// vertex (or geometry) output, and a varying the fragment reads but nothing
// writes is declared on the writing side, where it is simply undefined -- which
// is also what D3D gives a pixel shader for an input the vertex shader skipped.
// Replaces every occurrence of identifier `from` in GLSL text with `to`; a
// longer name that merely contains it (vs_TEXCOORD01 for vs_TEXCOORD0) stays.
void RenameIdentifier(std::string& text, std::string const& from, std::string const& to) {
  auto isName = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
  size_t at = 0;
  while ((at = text.find(from, at)) != std::string::npos) {
    bool const startsWord = at == 0 || !isName(text[at - 1]);
    bool const endsWord = at + from.size() >= text.size() || !isName(text[at + from.size()]);
    if (startsWord && endsWord) {
      text.replace(at, from.size(), to);
      at += to.size();
    } else {
      at += from.size();
    }
  }
}

std::string LinkStages(Vivify::Dxbc::GlslResult const& vertex, Vivify::Dxbc::GlslResult const* fragment,
                       Vivify::Dxbc::GlslResult const* geometry, int& version,
                       Vivify::Dxbc::TriangleTessellationResult const* tessellation = nullptr,
                       bool zeroMissingVertexInputs = false) {
  version = vertex.version;
  if (fragment != nullptr) version = std::max(version, fragment->version);
  if (geometry != nullptr) version = std::max(version, geometry->version);
  if (tessellation != nullptr) version = std::max(version, 320);

  std::string vs = WithVersion(vertex.source, version);
  std::string fs = fragment != nullptr ? WithVersion(fragment->source, version) : std::string();
  std::string gs = geometry != nullptr ? WithVersion(geometry->source, version) : std::string();
  // A pass-through varying the geometry stage renamed on its output: the
  // fragment stage reads the new name.
  if (geometry != nullptr && fragment != nullptr) {
    for (auto const& [from, to] : geometry->renamedVaryings) RenameIdentifier(fs, from, to);
  }

  if (fragment != nullptr) {
    std::string& feeder = geometry != nullptr ? gs : vs;
    auto const reads = DeclaredVaryings(fs, "in");
    auto const writes = DeclaredVaryings(feeder, "out");
    std::string missing;
    std::vector<std::string> missingVertexOutputs;
    for (auto const& [name, qualifiers] : reads) {
      auto it = writes.find(name);
      if (it == writes.end()) {
        missing += qualifiers + "out vec4 " + name + ";\n";
        if (zeroMissingVertexInputs && geometry == nullptr) missingVertexOutputs.push_back(name);
        continue;
      }
      if (it->second == qualifiers) continue;
      std::string const from = it->second + "out vec4 " + name + ";";
      std::string const to = qualifiers + "out vec4 " + name + ";";
      size_t const at = feeder.find(from);
      if (at != std::string::npos) feeder.replace(at, from.size(), to);
    }
    feeder = InsertDeclarations(feeder, missing);
    // When a geometry stage is intentionally removed, the fragment shader may
    // still read varyings that only the old geometry stage wrote. An output
    // declaration alone leaves those values undefined on GLES. V4's flat path
    // makes that fallback deterministic by explicitly writing zero after the
    // original vertex main has completed. Do not apply this to native geometry
    // pipelines: their geometry stage owns those varyings.
    if (!missingVertexOutputs.empty()) {
      size_t const mainAt = feeder.find("void main()");
      size_t const open = mainAt == std::string::npos ? std::string::npos : feeder.find('{', mainAt);
      if (open != std::string::npos) {
        int depth = 0;
        size_t close = std::string::npos;
        for (size_t i = open; i < feeder.size(); ++i) {
          if (feeder[i] == '{') ++depth;
          else if (feeder[i] == '}' && --depth == 0) { close = i; break; }
        }
        if (close != std::string::npos) {
          std::string const oldMain = "void main()";
          std::string const replacement = "void vivify_flat_fallback_main()";
          feeder.replace(mainAt, oldMain.size(), replacement);
          close += replacement.size() - oldMain.size();
          std::string wrapper = "\nvoid main() {\n  vivify_flat_fallback_main();\n";
          for (auto const& name : missingVertexOutputs) wrapper += "  " + name + " = vec4(0.0);\n";
          wrapper += "}\n";
          feeder.insert(close + 1, wrapper);
        }
      }
    }
  }

  std::string linked = "#ifdef VERTEX\n" + vs + "#endif\n";
  if (fragment != nullptr) linked += "#ifdef FRAGMENT\n" + fs + "#endif\n";
  if (geometry != nullptr) linked += "#ifdef GEOMETRY\n" + gs + "#endif\n";
  if (tessellation != nullptr) {
    // Exact section names read by this Unity player's
    // GlslGpuProgramGLES::Create (libunity 0x13e9c0c..0x13e9d0c).
    linked += "#ifdef HULL\n" + WithVersion(tessellation->control.source, version) + "#endif\n";
    linked += "#ifdef DOMAIN\n" + WithVersion(tessellation->evaluation.source, version) + "#endif\n";
  }
  return linked;
}

// For a vertex program whose geometry stage was dropped: a pipeline with a
// geometry stage often leaves the projection to it, and the vertex program
// then never writes gl_Position. Adds the standard object-to-clip transform
// -- unity_ObjectToWorld, then the view-projection (per eye from
// UnityStereoGlobals under multiview) -- run after the program's own main.
// False when there is no object-space position input to project.
bool WithProjectedPosition(std::string& vs) {
  if (vs.find("gl_Position") != std::string::npos) return true;
  if (vs.find("in vec4 in_POSITION0;") == std::string::npos) return false;
  size_t const mainAt = vs.find("void main()");
  if (mainAt == std::string::npos) return false;
  bool const multiview = vs.find("num_views") != std::string::npos;
  std::string declarations;
  if (vs.find("hlslcc_mtx4x4unity_ObjectToWorld") == std::string::npos) {
    declarations += "uniform vec4 hlslcc_mtx4x4unity_ObjectToWorld[4];\n";
  }
  std::string projection;
  if (multiview) {
    if (vs.find("uniform UnityStereoGlobals") == std::string::npos) {
      declarations += "layout(std140) uniform UnityStereoGlobals { vec4 vivify_cb_UnityStereoGlobals[68]; };\n";
    } else if (vs.find("vivify_cb_UnityStereoGlobals") == std::string::npos) {
      return false;  // declared under a name this does not know
    }
    // unity_StereoMatrixVP[eye] is rows 24 + 4 * eye of the block.
    projection =
        "  int vivify_row = 24 + 4 * int(gl_ViewID_OVR);\n"
        "  gl_Position = vivify_cb_UnityStereoGlobals[vivify_row] * vivify_world.x +\n"
        "      vivify_cb_UnityStereoGlobals[vivify_row + 1] * vivify_world.y +\n"
        "      vivify_cb_UnityStereoGlobals[vivify_row + 2] * vivify_world.z +\n"
        "      vivify_cb_UnityStereoGlobals[vivify_row + 3] * vivify_world.w;\n";
  } else {
    if (vs.find("hlslcc_mtx4x4unity_MatrixVP") == std::string::npos) {
      declarations += "uniform vec4 hlslcc_mtx4x4unity_MatrixVP[4];\n";
    }
    projection =
        "  gl_Position = hlslcc_mtx4x4unity_MatrixVP[0] * vivify_world.x + hlslcc_mtx4x4unity_MatrixVP[1] * "
        "vivify_world.y +\n"
        "      hlslcc_mtx4x4unity_MatrixVP[2] * vivify_world.z + hlslcc_mtx4x4unity_MatrixVP[3] * vivify_world.w;\n";
  }
  vs.replace(mainAt, std::string("void main()").size(), "void vivify_main()");
  vs.insert(vs.find("void vivify_main()"), declarations);
  // The program's own main can return from anywhere; wrapping it keeps every
  // path through it.
  size_t const end = vs.rfind('}');
  if (end == std::string::npos) return false;
  vs.insert(end + 1,
            "\nvoid main() {\n"
            "  vivify_main();\n"
            "  vec4 vivify_world = hlslcc_mtx4x4unity_ObjectToWorld[0] * in_POSITION0.x +\n"
            "      hlslcc_mtx4x4unity_ObjectToWorld[1] * in_POSITION0.y +\n"
            "      hlslcc_mtx4x4unity_ObjectToWorld[2] * in_POSITION0.z + hlslcc_mtx4x4unity_ObjectToWorld[3];\n" +
                projection + "}\n");
  return true;
}

// Turns a variant's m_ParsedForm parameters into the reflection its DXBC lost
// when Unity stripped RDEF out of it.
Vivify::Dxbc::ExternalReflection ReflectionFrom(SerializedFileParse::ProgramParameters const& parameters, bool explicitEye = false, bool namedInstances = false) {
  Vivify::Dxbc::ExternalReflection reflection;
  auto variableType = [](int32_t unityType) -> uint32_t {
    switch (unityType) {
      case 1: case 4: return 2;   // int, short
      case 2: return 1;           // bool
      case 5: return 19;          // uint
      default: return 3;          // float, half
    }
  };
  for (auto const& buffer : parameters.constantBuffers) {
    Vivify::Dxbc::ConstantBufferInfo info;
    info.name = buffer.name;
    info.size = static_cast<uint32_t>(std::max(buffer.size, 0));
    bool bound = false;
    for (auto const& binding : parameters.constantBufferBindings) {
      if (binding.name == buffer.name || (binding.name.empty() && binding.nameIndex == buffer.nameIndex)) {
        info.bindPoint = static_cast<uint32_t>(binding.index);
        bound = true;
        break;
      }
    }
    if (!bound || buffer.name.empty()) continue;
    info.uniformBlock = buffer.hasStructParams;
    // The per-eye camera matrices. Under the Quest's multiview rendering
    // Unity delivers them in a uniform block of this name -- that is how its
    // own multiview shaders read them -- and nothing keeps loose uniforms of
    // the same names current. Read as loose uniforms (as in every conversion
    // before this), they held some other camera's or an earlier frame's
    // matrices, and everything a translated shader drew landed in a
    // plausible but wrong place: Burning Sands' scenery and custom notes,
    // chords and chains included. The block is declared over Unity's full
    // layout (the same in 2019 and 2021): eight float4x4[2] then two
    // float4[2], 1088 bytes. Explicit-eye cameras cannot rely on XR updating
    // this block; retain the reflected named variables so Material setters
    // can supply both eye matrices/positions without touching engine globals.
    if (buffer.name == "UnityStereoGlobals") {
      info.uniformBlock = !explicitEye;
      info.size = std::max<uint32_t>(info.size, 1088u);
    }
    // A shader's own named cbuffer too big for loose uniforms becomes a
    // uniform block, pinned to the binding its parameters give it -- the way
    // Unity's own GLES output declares one (layout(binding = N), with a
    // matching binding entry). GLES gives every loose array element a whole
    // vec4 slot and Adreno has a few hundred, so AudioLink's LeftSampleBuffer/
    // RightSampleBuffer (eight float[1023] arrays) cannot be loose.
    //
    // Small ones stay loose. 0.14.0 made every named cbuffer a block, without
    // a binding, so every block in a program sat on binding 0 and read the
    // same buffer: a non-instanced note shader's colour lives in a small
    // cbuffer (UNITY_INSTANCING_BUFFER_START(Props) is CBUFFER_START(Props)
    // without instancing), and converted maps' custom notes came out grey.
    if (buffer.name != "$Globals" && buffer.name.rfind("Unity", 0) != 0 && buffer.size > 2048) {
      info.uniformBlock = true;
      info.explicitBinding = true;
    }
    // Only the layout Unity's instancing macros produce: an array of
    // whole-register structs, compiled at the placeholder length, ending the
    // buffer.
    if (buffer.hasStructParams && buffer.structSize > 0 && buffer.structSize % 16 == 0 &&
        buffer.structOffset >= 0 && buffer.structOffset % 16 == 0 && buffer.structArraySize > 0 &&
        buffer.structOffset + buffer.structSize * buffer.structArraySize >= buffer.size) {
      info.instancedArrayOffset = static_cast<uint32_t>(buffer.structOffset);
      info.instancedElementSize = static_cast<uint32_t>(buffer.structSize);
      // Match complete, unambiguous full-register slots. A float/vec2/vec3
      // may occupy an isolated slot (std140 padding before the next slot). In particular,
      // Unity's built-in PerDraw0 contains named object/world matrix arrays.
      // Unknown or packed records retain the old translator but are not
      // admitted by the new runtime ordinary-instancing gate.
      if (namedInstances && buffer.structSize <= 128 && buffer.structCount == 1 && buffer.structOffset == 0 && !buffer.structName.empty() &&
          buffer.structArraySize == 2 && buffer.size == buffer.structSize * buffer.structArraySize &&
          buffer.vectors.empty() && buffer.matrices.empty()) {
        std::vector<Vivify::Dxbc::ConstantBufferVariable> members;
        auto append = [&](SerializedFileParse::ProgramParameter const& p, bool matrix) {
          Vivify::Dxbc::ConstantBufferVariable v;
          v.name=p.name; v.startOffset=static_cast<uint32_t>(p.index);
          v.rows=matrix ? 4u : 1u; v.columns=matrix ? 4u : static_cast<uint32_t>(std::clamp(p.dim,1,4)); v.variableClass=matrix ? 3u : 1u;
          v.variableType=variableType(p.type); v.elements=static_cast<uint32_t>(std::max(p.arraySize,0));
          v.size=(matrix ? 64u : 16u)*std::max(1u,v.elements);
          if(p.index<0 || (matrix ? p.dim!=4 : (p.dim<1||p.dim>4)) || p.arraySize!=0 || v.variableType!=3 || v.name.empty()) v.size=0;
          members.push_back(std::move(v));
        };
        for(auto const& m:buffer.structMatrices)append(m,true);
        for(auto const& v:buffer.structVectors)append(v,false);
        std::sort(members.begin(),members.end(),[](auto const& a,auto const& b){return a.startOffset<b.startOffset;});
        uint32_t end=0; bool exact=!members.empty();
        for(auto const& m:members){if(!m.size || m.startOffset!=end){exact=false;break;}end+=m.size;}
        if(exact && end==info.instancedElementSize){info.instancedArrayName=buffer.structName;info.instancedMembers=std::move(members);}
      }
    }
    for (auto const& vector : buffer.vectors) {
      if (vector.name.empty()) continue;
      Vivify::Dxbc::ConstantBufferVariable variable;
      variable.name = vector.name;
      variable.startOffset = static_cast<uint32_t>(vector.index);
      variable.rows = 1;
      variable.columns = static_cast<uint32_t>(std::clamp(vector.dim, 1, 4));
      variable.elements = static_cast<uint32_t>(std::max(vector.arraySize, 0));
      variable.variableClass = (variable.elements == 0 && variable.columns == 1) ? 0u : 1u;
      variable.variableType = variableType(vector.type);
      variable.size = variable.elements > 0 ? variable.elements * 16u : variable.columns * 4u;
      info.variables.push_back(std::move(variable));
    }
    for (auto const& matrix : buffer.matrices) {
      if (matrix.name.empty()) continue;
      Vivify::Dxbc::ConstantBufferVariable variable;
      variable.name = matrix.name;
      variable.startOffset = static_cast<uint32_t>(matrix.index);
      variable.rows = static_cast<uint32_t>(std::clamp(matrix.dim, 1, 4));
      variable.columns = 4;
      variable.elements = static_cast<uint32_t>(std::max(matrix.arraySize, 0));
      variable.variableClass = 3;  // column-major matrix, as HLSL packs a cbuffer
      variable.variableType = 3;
      variable.size = 64u * std::max(variable.elements, 1u);
      info.variables.push_back(std::move(variable));
    }
    reflection.constantBuffers.push_back(std::move(info));
  }
  auto addResources = [&reflection](std::vector<SerializedFileParse::ProgramParameter> const& list, uint32_t type) {
    for (auto const& parameter : list) {
      if (parameter.name.empty() || parameter.index < 0) continue;
      Vivify::Dxbc::ResourceBinding binding;
      binding.name = parameter.name;
      binding.type = type;
      binding.bindPoint = static_cast<uint32_t>(parameter.index);
      reflection.resources.push_back(std::move(binding));
    }
  };
  addResources(parameters.textures, 2);
  addResources(parameters.buffers, 5);
  addResources(parameters.uavs, 6);
  return reflection;
}

struct LinkedShader {
  bool converted = false;
  std::string reason;
  std::vector<uint8_t> body;
  int variantsLinked = 0;
  int variantsRefused = 0;
  int stereoRemapped = 0;
  int stereoSplit = 0;
  int geometryDropped = 0;  // variants linked without their geometry stage
  int geometryLowered = 0;  // of those, the ones whose geometry work moved into the vertex stage
  int geometryGated = 0;    // of those, flattened ones that keep the stage's camera check
  int geometryOrthographic = 0;  // variants linked single-view: their geometry stage draws only in orthographic cameras
  int variantsSkipped = 0;  // program refs a Quest never selects, left alone
  int programsTranslated = 0;
  bool tessellationUntranslated = false;
  bool tessellationTranslated = false;
  bool grassBaked = false;
  std::set<std::string> variantReasons;  // why individual variants stayed on DirectX
};

LinkedShader ConvertThroughParsedForm(uint8_t const* nodeData, size_t nodeSize,
                                      SerializedFileParse::ShaderObject const& shader,
                                      ShaderConversionOptions const& conversionOptions,
                                      std::set<std::string> const& bundleShaderNames = {}) {
  using SerializedFileParse::ParsedProgramRef;
  LinkedShader out;

  auto decoded = SerializedFileParse::DecodeShaderPrograms(nodeData, nodeSize, shader);
  if (!decoded.ok) {
    out.reason = decoded.message.empty() ? "its program store could not be read" : decoded.message;
    return out;
  }

  // Only a Direct3D 11 store is converted, and only its one group.
  int32_t group = -1;
  for (size_t i = 0; i < shader.platforms.size(); i++) {
    if (shader.platforms[i] == SerializedFileParse::kShaderPlatformD3D11) group = static_cast<int32_t>(i);
  }
  if (group < 0) {
    out.reason = "it has no Direct3D 11 programs";
    return out;
  }

  std::map<uint32_t, size_t> entryAt;  // blob index -> position in decoded.programs
  int32_t entryCount = 0;
  for (size_t i = 0; i < decoded.programs.size(); i++) {
    if (decoded.programs[i].groupIndex != group) continue;
    entryAt[static_cast<uint32_t>(decoded.programs[i].blobIndex)] = i;
    entryCount++;
  }

  // Working copies: blob indices may be repointed below.
  std::vector<ParsedProgramRef> refs;
  for (auto const& ref : shader.programRefs) {
    if (!IsDirectXProgramType(ref.gpuProgramType)) continue;
    if (ref.stage == SerializedFileParse::kProgramStageRayTracing) continue;
    refs.push_back(ref);
  }
  if (refs.empty()) {
    out.reason = "m_ParsedForm lists no Direct3D 11 programs";
    return out;
  }

  // Droste2D's authored _PlayerViewTex points to the mono OrthoCameraPlayer
  // RenderTexture. Keep stereo projection, but sample the actual 2D resource.
  bool const viewYoinker = shader.name == "AshleyScarlet/ParticleScreen/Visualizer" && bundleShaderNames.contains("AreaLit/LightMeshClear");
  bool const dropGeometryForShader = conversionOptions.dropGeometryStages && !viewYoinker;
  bool const drosteMonoTexture=shader.name=="Mawntee/Droste2D" && bundleShaderNames.contains("AreaLit/LightMeshClear");
  if(drosteMonoTexture) {
    std::set<uint32_t> fixed;
    for(auto const& ref:refs)if(ref.hasParameterBlob&&ref.stage==SerializedFileParse::kProgramStageFragment&&fixed.insert(ref.parameterBlobIndex).second){
      auto at=entryAt.find(ref.parameterBlobIndex);if(at==entryAt.end())continue;
      auto& entry=decoded.programs[at->second];SerializedFileParse::ProgramParameters params;
      if(!entry.raw||!SerializedFileParse::ParseParameterBlob(shader.parameterSchema,entry.rawBytes.data(),entry.rawBytes.size(),params))continue;
      for(auto const& tex:params.textures)if(tex.name=="_PlayerViewTex"&&tex.dim==5&&tex.inlineTextureExtraOffset&&tex.inlineTextureExtraOffset+4<=entry.rawBytes.size()) {
        auto off=tex.inlineTextureExtraOffset;auto extra=ReadU32(entry.rawBytes.data()+off,false);
        if((extra>>1)==5)entry.rawBytes[off]=static_cast<uint8_t>((2u<<1)|(extra&1));
      }
    }
  }
  // 2021.3.10+ keeps each variant's parameters in a store entry of its own.
  for (auto& ref : refs) {
    if (!ref.hasParameterBlob) continue;
    auto at = entryAt.find(ref.parameterBlobIndex);
    if (at == entryAt.end()) continue;
    auto const& entry = decoded.programs[at->second];
    SerializedFileParse::ProgramParameters fromBlob;
    if (!entry.raw || !SerializedFileParse::ParseParameterBlob(shader.parameterSchema, entry.rawBytes.data(),
                                                              entry.rawBytes.size(), fromBlob)) {
      continue;
    }
    // Names first: a blob in Unity's inline layout carries only names, so the
    // stage's common parameters are matched against it by name.
    if (auto names = shader.passNames.find({ref.subShader, ref.pass}); names != shader.passNames.end()) {
      ref.parameters.ResolveNames(names->second);
      fromBlob.ResolveNames(names->second);
    }
    fromBlob.Merge(ref.parameters);  // plus the stage's common parameters
    ref.parameters = std::move(fromBlob);
  }

  // Passes that read a GrabPass texture, by (subshader, pass): their programs
  // get the screen-copy y convention of OpenGL (GlslOptions::flipScreenCopyY).
  std::set<std::pair<int32_t, int32_t>> grabPasses;
  for (auto const& ref : refs) {
    for (auto const& texture : ref.parameters.textures) {
      if (texture.name == "_GrabTexture" ||
          std::find(shader.grabTextures.begin(), shader.grabTextures.end(), texture.name) != shader.grabTextures.end())
        grabPasses.emplace(ref.subShader, ref.pass);
    }
  }

  // Unity before 2021.2 has no keyword table in m_ParsedForm; each program
  // carries its keywords by name instead. They are numbered here so variants
  // can be matched the same way either way.
  std::vector<std::string> keywordNames = shader.keywordNames;
  if (keywordNames.empty()) {
    std::map<std::string, uint16_t> ids;
    for (auto& ref : refs) {
      auto at = entryAt.find(ref.blobIndex);
      if (at == entryAt.end()) continue;
      auto const& program = decoded.programs[at->second];
      ref.keywordIndices.clear();
      for (auto const* list : {&program.keywords, &program.localKeywords}) {
        for (auto const& keyword : *list) {
          auto [it, added] = ids.emplace(keyword, static_cast<uint16_t>(keywordNames.size()));
          if (added) keywordNames.push_back(keyword);
          ref.keywordIndices.push_back(it->second);
        }
      }
    }
  }

  // Keep the original program identity even when the GLSL is generated from a
  // stereo twin. Unity 2019 stores variant keywords in the subprogram header.
  std::vector<uint32_t> originalInstanceBlobs;
  originalInstanceBlobs.reserve(refs.size());
  for (auto const& ref : refs) originalInstanceBlobs.push_back(ref.blobIndex);
  std::vector<SerializedFileParse::BytePatch> patches;
  auto patchU32 = [&patches](size_t at, uint32_t value) {
    patches.push_back({at, {static_cast<uint8_t>(value & 0xff), static_cast<uint8_t>((value >> 8) & 0xff),
                            static_cast<uint8_t>((value >> 16) & 0xff), static_cast<uint8_t>((value >> 24) & 0xff)}});
  };

  // Point each plain variant at its single-pass instanced twin. PC Vivify
  // bundles are built for SPI, so a stereo-aware shader carries both: the
  // plain one reads unity_MatrixVP -- one camera -- and the SPI one indexes
  // unity_StereoMatrixVP by an eye taken from the instance ID. On the Quest the
  // STEREO_INSTANCING_ON keyword is never enabled, so Unity picks the plain
  // variant; handing it the SPI code, translated for multiview, is what gives
  // each eye its own projection.
  //
  // Bundles built for Unity 2019 (PC Beat Saber before 1.29.4) use double-wide
  // single-pass stereo instead, keyword UNITY_SINGLE_PASS_STEREO, whose eye
  // comes from unity_StereoEyeIndex; the translator feeds that from the view.
  // Which refs get multiview code. Keyed by the ref's position in `refs`.
  std::vector<bool> multiviewRef(refs.size(), true);
  // Which refs hold single-pass instanced code: a STEREO_INSTANCING_ON variant,
  // or a plain variant pointed at one. Their vertex stage takes the eye from
  // the instance ID even when a geometry stage, not the vertex stage, writes
  // the layer, and the translator has to be told (stereoInstancedProgram).
  // 0.15.1 added that to the translator and never set it here, so its fix for
  // one-eye geometry shaders did not reach a converted bundle until 0.15.4.
  std::vector<bool> spiRef(refs.size(), false);
  for (size_t r = 0; r < refs.size(); r++) {
    for (uint16_t k : refs[r].keywordIndices) {
      if (k < keywordNames.size() && keywordNames[k] == "STEREO_INSTANCING_ON") spiRef[r] = true;
    }
  }

  // The separate-variants path needs to rename the stereo keyword. In a 2021
  // bundle that is one entry of m_KeywordNames, rewritten in place, which only
  // fits for STEREO_INSTANCING_ON: 20 characters against STEREO_MULTIVIEW_ON's
  // 19, the same 24 bytes once aligned.
  //
  // A 2019 bundle is never split. Its variants are chosen through each pass's
  // m_NameIndices, not the keyword strings in the program entries, so renaming
  // the keyword in the entries left the stereo variants unreachable: the eye
  // cameras drew the single-view plain programs, which draw nothing into a
  // multiview target, and notes and most visuals went invisible (0.14.0-0.14.4).
  //
  // 0.14.8 renames it where a 2019 bundle does keep it: each pass's
  // m_NameIndices key, aligned the same way, so the same in-place rewrite
  // fits. Without it single-screen cameras (replay and recording renderers,
  // spectator cameras) drew nothing of a converted 2019 map, since its plain
  // variants held multiview programs.
  bool const namesInEntries = shader.keywordNames.empty();
  int32_t splitKeyword = -1;
  if (conversionOptions.separateStereoVariants && !conversionOptions.singleViewOnly && !namesInEntries) {
    for (size_t i = 0; i < keywordNames.size() && splitKeyword < 0; i++) {
      if (keywordNames[i] == "STEREO_INSTANCING_ON" && i < shader.keywordNameFileOffsets.size() &&
          shader.keywordNameFileOffsets[i] != 0) {
        splitKeyword = static_cast<int32_t>(i);
      }
    }
  }
  // Preserve R80 grass-family stereo selection for ordinary variants only.
  // Do not change other Unity 2019 bundles or revive GPU instancing.
  bool const splitGrassFamily2019 = bundleShaderNames.contains("Roystan/Grass") &&
      std::find(keywordNames.begin(), keywordNames.end(), "INSTANCING_ON") != keywordNames.end() &&
      std::none_of(refs.begin(),refs.end(),[](auto const& ref){return ref.stage == SerializedFileParse::kProgramStageGeometry || ref.stage == SerializedFileParse::kProgramStageHull || ref.stage == SerializedFileParse::kProgramStageDomain;});
  if (conversionOptions.separateStereoVariants && !conversionOptions.singleViewOnly &&
      (conversionOptions.splitUnity2019 || splitGrassFamily2019) && namesInEntries &&
      !shader.stereoNameIndexFileOffsets.empty()) {
    for (size_t i = 0; i < keywordNames.size() && splitKeyword < 0; i++) {
      if (keywordNames[i] == "STEREO_INSTANCING_ON") splitKeyword = static_cast<int32_t>(i);
    }
  }
  auto hasKeyword = [](ParsedProgramRef const& ref, int32_t keyword) {
    return std::find(ref.keywordIndices.begin(), ref.keywordIndices.end(), keyword) != ref.keywordIndices.end();
  };
  auto twinOf = [&](ParsedProgramRef const& plain, int32_t keyword) -> ParsedProgramRef const* {
    for (auto const& spi : refs) {
      if (spi.subShader != plain.subShader || spi.pass != plain.pass || spi.stage != plain.stage ||
          spi.player != plain.player || spi.list != plain.list || spi.hardwareTier != plain.hardwareTier) {
        continue;
      }
      if (!hasKeyword(spi, keyword)) continue;
      std::vector<uint16_t> without;
      for (uint16_t k : spi.keywordIndices) {
        if (static_cast<int32_t>(k) != keyword) without.push_back(k);
      }
      std::vector<uint16_t> mine = plain.keywordIndices;
      std::sort(without.begin(), without.end());
      std::sort(mine.begin(), mine.end());
      if (without == mine) return &spi;
    }
    return nullptr;
  };

  auto hasGrab = [&](std::string_view name) {
    return std::find(shader.grabTextures.begin(), shader.grabTextures.end(), name) != shader.grabTextures.end();
  };
  bool const algaeScene = bundleShaderNames.contains("Custom/Grass") &&
      bundleShaderNames.contains("Custom/metal_fakeLighting");
  bool const water = (shader.name == "Silent/Clear Water" && hasGrab("_GrabTextureWater")) ||
      (shader.name == "Mochie/Water" && hasGrab("_MWGrab"));
  bool const blackHole = shader.name == "You/BlackHole" && hasGrab("_GrabTexture1") &&
      !bundleShaderNames.contains("You/ReflectiveNote");
  bool const redGrab = hasGrab("_GrabTexture1") && NativeGrabFix::Candidate(shader.name,"_GrabTexture1");
  // The actual cameras have distinct view/projection matrices. Use original
  // mono code AND its original binding layout, not SPI with stale mono metadata.
  bool const genuineMono = conversionOptions.singleViewOnly && conversionOptions.namespaceEyeShaders &&
      conversionOptions.singleViewStereoEye >= 0 && !conversionOptions.singleViewBlit &&
      !conversionOptions.nativePerspectiveDonor && (algaeScene || shader.name == "Bytesized/Grass" || water || viewYoinker || redGrab || shader.name == "nasafrasa/Stars" ||
      WireframePolicy::MonoSceneDonor(conversionOptions.wireframeMonoDonors, conversionOptions.singleViewOnly,
        conversionOptions.namespaceEyeShaders, conversionOptions.singleViewStereoEye, conversionOptions.singleViewBlit,
        conversionOptions.nativePerspectiveDonor, shader.name));
  // Repair bindings only for the verified screen-grab water/black-hole shaders.
  // Preserve all other shaders and the VHS path byte-for-byte.
  bool incompleteInstanceBindings = false, incompleteParticleBindings = false;
  bool const proceduralPath = conversionOptions.preserveProceduralVariants &&
      std::none_of(refs.begin(),refs.end(),[](auto const& ref){return ref.stage >= 2;});
  auto isProcedural = [&](ParsedProgramRef const& ref) {
    return std::any_of(ref.keywordIndices.begin(),ref.keywordIndices.end(),[&](auto k){return k<keywordNames.size()&&keywordNames[k]=="PROCEDURAL_INSTANCING_ON";});
  };
  auto copyTwinParameters = [&](ParsedProgramRef const& plain, ParsedProgramRef const& spi) -> bool {
    // Do not change any GPU-instanced/procedural variants, even unused ones.
    for (auto k : plain.keywordIndices) if (k < keywordNames.size()) {
      auto const& name = keywordNames[k];
      if (name == "DOTS_INSTANCING_ON" || (!conversionOptions.preserveInstancingVariants && name == "INSTANCING_ON") || (!proceduralPath && name == "PROCEDURAL_INSTANCING_ON")) return false;
    }
    if (plain.hasParameterBlob && spi.hasParameterBlob && plain.parameterBlobIndexFileOffset) {
      patchU32(plain.parameterBlobIndexFileOffset, spi.parameterBlobIndex);
      return true;
    }
    if (plain.hasParameterBlob || spi.hasParameterBlob || plain.inlineParameterRanges.empty() ||
        plain.inlineParameterRanges.size() != spi.inlineParameterRanges.size()) return false;
    std::vector<SerializedFileParse::BytePatch> records;
    for (auto const& [name, dst] : plain.inlineParameterRanges) {
      auto it = spi.inlineParameterRanges.find(name);
      if (it == spi.inlineParameterRanges.end()) return false;
      auto const src = it->second;
      if (dst.first > nodeSize || dst.second > nodeSize - dst.first || src.first > nodeSize ||
          src.second > nodeSize - src.first || !dst.second || (dst.second % 4) != (src.second % 4)) return false;
      if (dst.second == src.second && std::memcmp(nodeData + dst.first, nodeData + src.first, dst.second) == 0) continue;
      records.push_back({dst.first, std::vector<uint8_t>(nodeData + src.first, nodeData + src.first + src.second), dst.second});
    }
    patches.insert(patches.end(), records.begin(), records.end());
    return true;
  };
  if (conversionOptions.singleViewOnly) {
    // Replay render mode: every program single-view, each variant its own
    // code, no keyword renamed. Only single-screen cameras can draw these.
    std::fill(multiviewRef.begin(), multiviewRef.end(), false);
    if (conversionOptions.singleViewStereoEye >= 0 && !genuineMono) {
      // Unlike a spectator camera, an eye-specific camera must retain stereo
      // logic. The mono variant may have eye zero folded into its bytecode.
      // Use its stereo twin where available, then bake the requested eye.
      for (char const* name : {"STEREO_INSTANCING_ON", "UNITY_SINGLE_PASS_STEREO"}) {
        auto keyword = std::find(keywordNames.begin(), keywordNames.end(), name);
        if (keyword == keywordNames.end()) continue;
        auto const index = static_cast<int32_t>(keyword - keywordNames.begin());
        for (size_t r = 0; r < refs.size(); ++r) {
          auto& plain = refs[r];
          if (plain.stereoRemapped || hasKeyword(plain, index)) continue;
          auto const* twin = twinOf(plain, index);
          if (twin == nullptr) continue;
          if (plain.blobIndex != twin->blobIndex) {
            bool const particleTwin = proceduralPath && isProcedural(plain);
            bool const instancedTwin = particleTwin || (conversionOptions.preserveInstancingVariants &&
                std::any_of(plain.keywordIndices.begin(), plain.keywordIndices.end(), [&](auto k) {
                  return k < keywordNames.size() && keywordNames[k] == "INSTANCING_ON";
                }));
            if (instancedTwin && !copyTwinParameters(plain, *twin)) { (particleTwin ? incompleteParticleBindings : incompleteInstanceBindings) = true; continue; }
            plain.blobIndex = twin->blobIndex;
            plain.parameters = twin->parameters;
            patchU32(plain.blobIndexFileOffset, plain.blobIndex);
            out.stereoRemapped++;
          }
          plain.stereoRemapped = true;
          spiRef[r] = std::string_view(name) == "STEREO_INSTANCING_ON";
        }
      }
    }
  } else if (splitKeyword >= 0) {
    // Plain variants that have a stereo twin get single-view code of their
    // own program; the twins keep theirs, translated for multiview, under
    // STEREO_MULTIVIEW_ON. A plain variant without a twin still gets multiview
    // code, as before: it is the only program the eye cameras can use.
    for (size_t r = 0; r < refs.size(); r++) {
      if (hasKeyword(refs[r], splitKeyword)) {
        out.stereoSplit++;
      } else if (twinOf(refs[r], splitKeyword) != nullptr) {
        multiviewRef[r] = false;
      }
    }
    std::vector<uint8_t> name = {19, 0, 0, 0};
    for (char c : std::string_view("STEREO_MULTIVIEW_ON")) name.push_back(static_cast<uint8_t>(c));
    name.push_back(0);  // alignment, where STEREO_INSTANCING_ON's last character was
    if (namesInEntries) {
      for (size_t at : shader.stereoNameIndexFileOffsets) patches.push_back({at, name});
    } else {
      patches.push_back({shader.keywordNameFileOffsets[static_cast<size_t>(splitKeyword)], name});
    }
  } else {
    for (char const* stereoKeyword : {"STEREO_INSTANCING_ON", "UNITY_SINGLE_PASS_STEREO"}) {
    int32_t spiKeyword = -1;
    for (size_t i = 0; i < keywordNames.size(); i++) {
      if (keywordNames[i] == stereoKeyword) spiKeyword = static_cast<int32_t>(i);
    }
    if (spiKeyword >= 0) {
      for (auto& plain : refs) {
        if (plain.stereoRemapped) continue;
        if (std::find(plain.keywordIndices.begin(), plain.keywordIndices.end(), spiKeyword) !=
            plain.keywordIndices.end()) {
          continue;
        }
        for (auto const& spi : refs) {
          if (spi.subShader != plain.subShader || spi.pass != plain.pass || spi.stage != plain.stage ||
              spi.player != plain.player || spi.list != plain.list || spi.hardwareTier != plain.hardwareTier) {
            continue;
          }
          if (std::find(spi.keywordIndices.begin(), spi.keywordIndices.end(), spiKeyword) ==
              spi.keywordIndices.end()) {
            continue;
          }
          std::vector<uint16_t> without;
          for (uint16_t k : spi.keywordIndices) {
            if (static_cast<int32_t>(k) != spiKeyword) without.push_back(k);
          }
          std::vector<uint16_t> mine = plain.keywordIndices;
          std::sort(without.begin(), without.end());
          std::sort(mine.begin(), mine.end());
          if (without != mine) continue;
          if (plain.blobIndex != spi.blobIndex) {
            // The twin's code reads the twin's parameters. Do not select an
            // ordinary instance program with the wrong serialized layout.
            bool const particleTwin = proceduralPath && isProcedural(plain);
            bool const instancedTwin = particleTwin || (conversionOptions.preserveInstancingVariants &&
                std::any_of(plain.keywordIndices.begin(), plain.keywordIndices.end(), [&](auto k) {
                  return k < keywordNames.size() && keywordNames[k] == "INSTANCING_ON";
                }));
            if (instancedTwin) {
              if(!copyTwinParameters(plain, spi)) { (particleTwin ? incompleteParticleBindings : incompleteInstanceBindings) = true; break; }
            } else if (water || blackHole || (redGrab && plain.hasParameterBlob) || shader.name == "nasafrasa/Stars" || viewYoinker) copyTwinParameters(plain, spi);
            plain.blobIndex = spi.blobIndex;
            plain.parameters = spi.parameters;
            patchU32(plain.blobIndexFileOffset, spi.blobIndex);
            out.stereoRemapped++;
          }
          plain.stereoRemapped = true;
          if (std::string_view(stereoKeyword) == "STEREO_INSTANCING_ON") {
            spiRef[static_cast<size_t>(&plain - refs.data())] = true;
          }
          break;
        }
      }
    }
    }
  }

  // Translate each program the variants use, once.
  auto indexOf = [&](ParsedProgramRef const& ref) { return static_cast<size_t>(&ref - refs.data()); };
  // Keyed by entry and mode: one entry can be translated both ways when a
  // plain and a stereo variant share it.
  std::map<std::tuple<uint32_t, bool, bool, bool>, Vivify::Dxbc::GlslResult> translated;
  // Grab textures of an isolated donor get names of their own (0.15.35). A
  // named GrabPass copies the screen once per frame for the first object
  // that uses the name, whatever camera draws it. The separate-eye cameras
  // draw before the main camera, so the left eye's copy was the only one: the
  // right eye refracted the left eye's picture, and the main camera's
  // two-eye copy came from the previous frame. Aether's glass rocks went
  // flat and lagged, and its shockwave became a tilted square. With a name
  // per donor, every eye (and the mono camera) grabs its own picture.
  std::string const grabSuffix =
      !(conversionOptions.namespaceEyeShaders || conversionOptions.namespaceSingleViewShaders) ? std::string() :
      conversionOptions.nativePerspectiveDonor ? std::string("__VivifyNative") :
      conversionOptions.namespaceSingleViewShaders ? std::string("__VivifyMono") :
      std::string(conversionOptions.singleViewBlit ? "__VivifyBlitEye" : "__VivifyEye") +
          std::to_string(conversionOptions.singleViewStereoEye);
  bool const resolvedEyeGrab = redGrab && conversionOptions.namespaceEyeShaders &&
      conversionOptions.singleViewStereoEye >= 0 && !conversionOptions.singleViewBlit &&
      !conversionOptions.nativePerspectiveDonor;
  auto renameGrabTextures = [&](Vivify::Dxbc::GlslResult& result) {
    if (grabSuffix.empty() || !result.ok) return;
    auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    for (auto const& grab : shader.grabTextures) {
      if (grab.empty()) continue;
      std::string const renamed = resolvedEyeGrab && NativeGrabFix::Candidate(shader.name,grab)
          ? NativeGrabFix::ResolvedEyeName(grab,conversionOptions.singleViewStereoEye) : grab + grabSuffix;
      for (size_t at = result.source.find(grab); at != std::string::npos; at = result.source.find(grab, at)) {
        bool const startOk = at == 0 || !word(result.source[at - 1]);
        bool const endOk = at + grab.size() >= result.source.size() || !word(result.source[at + grab.size()]);
        if (startOk && endOk) { result.source.replace(at, grab.size(), renamed); at += renamed.size(); }
        else at += grab.size();
      }
      for (auto* list : {&result.samplers, &result.uniforms})
        for (auto& name : *list) if (name == grab) name = renamed;
    }
  };
  auto translate = [&](ParsedProgramRef const& ref, bool forceMultiview = false,
                       bool forceSingleView = false) -> Vivify::Dxbc::GlslResult const* {
    uint32_t const blob = ref.blobIndex;
    bool const multiview = !forceSingleView && (forceMultiview || multiviewRef[indexOf(ref)]);
    Vivify::Dxbc::GlslOptions options;
    options.multiview = multiview;
    options.singleViewStereoEye = (forceMultiview || genuineMono) ? -1 : conversionOptions.singleViewStereoEye;
    if (options.singleViewStereoEye >= 0) {
      options.singleViewTextures = {"_CameraDepthTexture", "_CameraDepthNormalsTexture",
                                   "_CameraMotionVectorsTexture", "_CameraOpaqueTexture", "_GrabTexture"};
      options.singleViewTextures.insert(options.singleViewTextures.end(), shader.grabTextures.begin(), shader.grabTextures.end());
      if (conversionOptions.singleViewBlit) options.singleViewTextures.push_back("_MainTex");
    }
    if (multiview) {
      // Under two-eye rendering a screen grab is a two-layer array; a grab the
      // PC shader declared 2D is read at the drawing eye's layer (0.15.36).
      options.viewLayerTextures = {"_GrabTexture"};
      options.viewLayerTextures.insert(options.viewLayerTextures.end(), shader.grabTextures.begin(), shader.grabTextures.end());
    }
    if(drosteMonoTexture)options.singleViewTextures.push_back("_PlayerViewTex");
    bool const spi = (multiview || options.singleViewStereoEye >= 0) && spiRef[indexOf(ref)];
    options.stereoInstancedProgram = spi;
    options.geometryRightEyeCopy = conversionOptions.geometryRightEyeCopy;
    options.flipScreenCopyY = grabPasses.contains({ref.subShader, ref.pass});
    // Exact successful Clear Water coordinate correction, not the later depth repair.
    options.flipReconstructedGrabY = options.flipScreenCopyY &&
        shader.name == "Silent/Clear Water" && hasGrab("_GrabTextureWater");
    auto cached = translated.find({blob, multiview, spi, options.flipScreenCopyY});
    if (cached == translated.end()) {
      Vivify::Dxbc::GlslResult result;
      auto at = entryAt.find(blob);
      if (at == entryAt.end()) {
        result.error = "entry " + std::to_string(blob) + " is not in the store";
      } else {
        auto const& program = decoded.programs[at->second];
        if (program.raw || !IsTranslatableDirectXProgram(program.programType)) {
          result.error = "entry " + std::to_string(blob) + " is not DirectX bytecode";
        } else {
          auto const reflection = ReflectionFrom(ref.parameters, options.singleViewStereoEye >= 0, conversionOptions.preserveInstancingVariants);
          Vivify::Dxbc::GlslOptions withReflection = options;
          withReflection.reflection = &reflection;
          result = Vivify::Dxbc::TranslateDxbcToGlsl(program.code.empty() ? nullptr : program.code.data(),
                                                     program.code.size(), withReflection);
          if (result.ok) {
            out.programsTranslated++;
            renameGrabTextures(result);
            // Correct only the screen visualizer's primitive input; preserve
            // the stable AreaLit geometry translator and all other programs.
            if(viewYoinker && ref.stage==SerializedFileParse::kProgramStageGeometry) {
              std::string const from="ivec4(gl_PrimitiveID)";
              for(size_t at=result.source.find(from);at!=std::string::npos;at=result.source.find(from,at+1))
                result.source.replace(at,from.size(),"ivec4(gl_PrimitiveIDIn)");
            }
            if(ref.stage==SerializedFileParse::kProgramStageFragment) {
              ClearWaterDepth::Repair(shader.name,hasGrab("_GrabTextureWater"),result.source);
              FinalEffects::Repair(shader.name,hasGrab("_MWGrab"),result.source);
              FinalEffects::RepairWaterGrabDepthY(shader.name,hasGrab("_MWGrab"),multiview && options.flipScreenCopyY,result.source);
            }
            // The authored grass MeshFilters supply triangles, not points.
            // Adapt only the two known point shaders in isolated scene-eye
            // donors. Lifelike uses this reduced-density route if its full
            // tessellation pipeline cannot be prepared on this device.
            bool const algaeGrass = shader.name == "Custom/Grass" &&
                result.source.find("_BladeCount") != std::string::npos &&
                result.source.find("layout(triangle_strip, max_vertices = 48) out;") != std::string::npos &&
                result.source.find("vs_TEXCOORD0[0]") != std::string::npos &&
                result.source.find("vs_TEXCOORD1[0]") != std::string::npos;
            bool const lifeFallback = shader.name == "Bytesized/Grass" && !conversionOptions.uniformTriangleTessellation &&
                result.source.find("layout(triangle_strip, max_vertices = 7) out;") != std::string::npos &&
                result.source.find("_BladeHeight") != std::string::npos &&
                result.source.find("gl_in[0].gl_Position") != std::string::npos &&
                result.source.find("vs_NORMAL0[0]") != std::string::npos &&
                result.source.find("vs_TANGENT0[0]") != std::string::npos;
            if ((algaeGrass || lifeFallback) && conversionOptions.namespaceEyeShaders &&
                conversionOptions.singleViewStereoEye >= 0 && !conversionOptions.singleViewBlit &&
                !conversionOptions.nativePerspectiveDonor && ref.stage == SerializedFileParse::kProgramStageGeometry) {
              std::string const from = "layout(points) in;";
              auto at = result.source.find(from);
              if (at != std::string::npos) result.source.replace(at, from.size(), "layout(triangles) in;");
            }
          } else {
            out.variantReasons.insert(result.error);
          }
        }
      }
      cached = translated.emplace(std::make_tuple(blob, multiview, spi, options.flipScreenCopyY), std::move(result)).first;
    }
    return cached->second.ok ? &cached->second : nullptr;
  };

  // Variants a Quest never selects, skipped when asked: their entries stay
  // DirectX, so Unity drops them instead of loading and compiling them. In
  // 743Aether that is 573 of 774 program references:
  //   - GPU instancing (INSTANCING_ON and kin): the mod turns instancing off
  //     on every material of a converted bundle when it loads, so never on;
  //   - unsplit single-pass stereo (STEREO_INSTANCING_ON,
  //     UNITY_SINGLE_PASS_STEREO): never on in a Quest; the plain variant
  //     already carries its code. A split shader's renamed variants are kept.
  bool const ordinaryInstancePath = conversionOptions.preserveInstancingVariants && shader.name != "Roystan/Grass" &&
      std::none_of(refs.begin(),refs.end(),[](auto const& ref){return ref.stage >= 2;});
  auto unusable = [&](ParsedProgramRef const& ref) {
    if (!conversionOptions.skipQuestUnusedVariants) return false;
    for (uint16_t k : ref.keywordIndices) {
      if (k >= keywordNames.size()) continue;
      std::string const& name = keywordNames[k];
      if (name == "DOTS_INSTANCING_ON" || (name == "PROCEDURAL_INSTANCING_ON" && !proceduralPath) || (name == "INSTANCING_ON" && !ordinaryInstancePath)) return true;
      if (splitKeyword < 0 && (name == "STEREO_INSTANCING_ON" || name == "UNITY_SINGLE_PASS_STEREO")) return true;
    }
    return false;
  };

  auto instanceMode = [&](ParsedProgramRef const& ref) {
    int mode = 0;
    for (auto k : ref.keywordIndices) if (k < keywordNames.size()) {
      if (keywordNames[k] == "INSTANCING_ON") mode |= 1;
      if (keywordNames[k] == "PROCEDURAL_INSTANCING_ON") mode |= 2;
      if (keywordNames[k] == "DOTS_INSTANCING_ON") mode |= 4;
    }
    return mode;
  };
  auto bestStageMatch = [&](std::vector<ParsedProgramRef const*> const& candidates, ParsedProgramRef const& wanted) {
    if (!ordinaryInstancePath && !proceduralPath) return BestMatch(candidates, wanted);
    std::vector<ParsedProgramRef const*> matching;
    int const mode = instanceMode(wanted);
    auto sameStereo = [&](ParsedProgramRef const& c) {
      return multiviewRef[indexOf(c)] == multiviewRef[indexOf(wanted)] && spiRef[indexOf(c)] == spiRef[indexOf(wanted)];
    };
    for (auto* candidate : candidates) if (instanceMode(*candidate) == mode && (!mode || sameStereo(*candidate))) matching.push_back(candidate);
    // A non-vertex stage may omit INSTANCING_ON when it never reads it.
    // Do not match different stereo delivery modes or use an ordinary vertex
    // for an instanced fragment.
    if (matching.empty() && mode && !candidates.empty() &&
        std::all_of(candidates.begin(), candidates.end(), [&](auto* c) { return c->stage != 0 && instanceMode(*c) == 0; }))
      for(auto* candidate:candidates)if(sameStereo(*candidate))matching.push_back(candidate);
    return BestMatch(matching, wanted);
  };
  std::map<VariantKey, std::vector<ParsedProgramRef const*>> byStage[5];
  bool tessellation = false;
  bool const grassCandidate = shader.name == "Roystan/Grass" && namesInEntries;
  for (auto const& ref : refs) {
    VariantKey const key{ref.subShader, ref.pass, ref.player, ref.list};
    if (unusable(ref)) {
      out.variantsSkipped++;
      continue;
    }
    if (ref.stage == SerializedFileParse::kProgramStageHull || ref.stage == SerializedFileParse::kProgramStageDomain) {
      tessellation = true;
      if (!conversionOptions.uniformTriangleTessellation && !grassCandidate) {
        out.tessellationUntranslated = true;
        out.variantReasons.insert("hull/domain tessellation stages remain DirectX; linked vertex/fragment/geometry programs are partial coverage");
        continue;
      }
    }
    if (ref.stage >= 0 && ref.stage <= 4) byStage[ref.stage][key].push_back(&ref);
  }

  // What each store entry has been assigned, so an entry shared by variants
  // that link to different programs is split rather than overwritten.
  std::map<uint32_t, std::string> assigned;
  std::map<uint32_t,std::vector<uint8_t>> assignedTrailing;
  using Keywords = std::pair<std::vector<std::string>, std::vector<std::string>>;
  std::map<uint32_t, Keywords> assignedInstanceKeywords;
  std::vector<SerializedFileParse::ShaderSubProgram> added;
  auto place = [&](ParsedProgramRef const& ref, std::string const& linked, int version, std::vector<uint8_t> const* trailingOverride=nullptr) {
    uint32_t blob = ref.blobIndex;
    std::string source = linked;
    // Some AreaLit vertex and fragment references share the linked program.
    // Apply the exact fragment-only bit-plane patterns to every emitted copy.
    if (shader.name == "AreaLit/LightMeshClear") FinalEffects::Repair(shader.name,false,source);
    AreaLitReconstruction::Repair(shader.name,source);
    AreaLitNativePrecision::Apply(shader.name,source);
    AreaLitArithmetic::Apply(shader.name,source);
    AreaLitBounds::Apply(shader.name,source);
    if (conversionOptions.specializeImmutableMaterialFeatures)
      MaterialSpecialization::Specialize(source);
    // R142F.16: retired the R138/R139/R142 linked shader performance rewrite.
    // AreaLit repairs above stay. Do not put that pass back on this source.
    std::optional<Keywords> instanceKeywords;
    if (((ordinaryInstancePath && instanceMode(ref)==1) || (proceduralPath && instanceMode(ref)==2)) && namesInEntries) {
      auto original = entryAt.find(originalInstanceBlobs[indexOf(ref)]);
      if (original == entryAt.end()) return false;
      auto const& entry = decoded.programs[original->second];
      instanceKeywords = Keywords{entry.keywords, entry.localKeywords};
      if (splitKeyword >= 0) {
        for (auto* list : {&instanceKeywords->first, &instanceKeywords->second})
          for (auto& k : *list) if (k == "STEREO_INSTANCING_ON") k = "STEREO_MULTIVIEW_ON";
      }
    }
    auto existing = assigned.find(blob);
    bool keywordConflict = instanceKeywords ?
        (!assignedInstanceKeywords.contains(blob) || assignedInstanceKeywords.at(blob) != *instanceKeywords) :
        assignedInstanceKeywords.contains(blob);
    if (existing != assigned.end() && (existing->second != source || keywordConflict || (trailingOverride && (!assignedTrailing.contains(blob)||assignedTrailing.at(blob)!=*trailingOverride)))) {
      // Another variant already wrote a different program here: give this one
      // its own entry, cloned from the original so it keeps its keywords.
      auto base = entryAt.find(ref.blobIndex);
      if (base == entryAt.end()) return false;
      SerializedFileParse::ShaderSubProgram copy = decoded.programs[base->second];
      copy.blobIndex = copy.programIndex = entryCount + static_cast<int32_t>(added.size());
      copy.segment = 0;
      blob = static_cast<uint32_t>(copy.blobIndex);
      added.push_back(std::move(copy));
      patchU32(ref.blobIndexFileOffset, blob);
    }
    // Unity 2019 stores texture parameters inline. The five red capture
    // families use a single 16-byte texture record, whose dimension byte
    // remains 2 even when the linked GLSL uses a 2D array. Match the complete
    // verified record shape and pass name; never modify a mono sampler.
    if (redGrab && !ref.hasParameterBlob && ref.stage == SerializedFileParse::kProgramStageFragment &&
        source.find("sampler2DArray _GrabTexture1;") != std::string::npos) {
      auto range = ref.inlineParameterRanges.find("m_TextureParams");
      auto names = shader.passNames.find({ref.subShader,ref.pass});
      if (range != ref.inlineParameterRanges.end() && names != shader.passNames.end()) {
        auto const [at,n] = range->second;
        if (n == 20 && at <= nodeSize && n <= nodeSize-at && ReadU32(nodeData+at,false)==1 &&
            ReadU32(nodeData+at+8,false)==0 && ReadU32(nodeData+at+12,false)==0 &&
            nodeData[at+16]==0 && nodeData[at+17]==2 && nodeData[at+18]==0 && nodeData[at+19]==0) {
          auto name = names->second.find(static_cast<int32_t>(ReadU32(nodeData+at+4,false)));
          if (name != names->second.end() && name->second == "_GrabTexture1")
            patches.push_back({at+17,{5}});
        }
      }
    }
    if(drosteMonoTexture&&!ref.hasParameterBlob&&ref.stage==SerializedFileParse::kProgramStageFragment&&source.find("sampler2D _PlayerViewTex;")!=std::string::npos){
      auto range=ref.inlineParameterRanges.find("m_TextureParams");auto names=shader.passNames.find({ref.subShader,ref.pass});
      if(range!=ref.inlineParameterRanges.end()&&names!=shader.passNames.end()){
        auto [at,n]=range->second;
        if(n==20&&at<=nodeSize&&n<=nodeSize-at&&ReadU32(nodeData+at,false)==1&&nodeData[at+17]==5&&nodeData[at+18]==0&&nodeData[at+19]==0){
          auto name=names->second.find(static_cast<int32_t>(ReadU32(nodeData+at+4,false)));
          if(name!=names->second.end()&&name->second=="_PlayerViewTex")patches.push_back({at+17,{2}});
        }
      }
    }
    assigned[blob] = source;
    if (instanceKeywords) assignedInstanceKeywords[blob] = std::move(*instanceKeywords);
    if(trailingOverride)assignedTrailing[blob]=*trailingOverride;
    int32_t const type = GlesProgramTypeForVersion(version);
    patches.push_back({ref.gpuProgramTypeFileOffset, {static_cast<uint8_t>(static_cast<int8_t>(type))}});
    return true;
  };

  std::set<VariantKey> keys;
  for (auto const& stage : byStage) {
    for (auto const& [key, _] : stage) keys.insert(key);
  }
  // Atomically lower the verified uniform grass family. No map identity or
  // donor assets: require the actual five compiled stages and inline bindings.
  if (grassCandidate && tessellation) {
    struct Plan { ParsedProgramRef const* v; ParsedProgramRef const* f; ParsedProgramRef const* g; std::string source; int version; std::vector<uint8_t> trailing; };
    std::vector<Plan> plans;
    std::vector<SerializedFileParse::BytePatch> grassPatches;
    std::set<ParsedProgramRef const*> fragmentsCovered;
    bool valid = true;
    std::string why = "stage or binding shape";
    auto exact = [](auto const& candidates, ParsedProgramRef const& wanted) -> ParsedProgramRef const* {
      auto kw=wanted.keywordIndices;std::sort(kw.begin(),kw.end());ParsedProgramRef const* found=nullptr;
      for(auto* c:candidates){auto other=c->keywordIndices;std::sort(other.begin(),other.end());if(c->hardwareTier==wanted.hardwareTier&&kw==other){if(found)return nullptr;found=c;}}
      return found;
    };
    auto parse = [&](ParsedProgramRef const& ref) {auto it=entryAt.find(ref.blobIndex);if(it==entryAt.end())return Vivify::Dxbc::Program{};auto const& p=decoded.programs[it->second];return Vivify::Dxbc::ParseProgram(p.code.data(),p.code.size());};
    auto physical = [&](ParsedProgramRef const& r)->ParsedProgramRef const* {for(auto const& p:shader.programRefs)if(p.blobIndex==r.blobIndex&&p.stage==r.stage&&p.subShader==r.subShader&&p.pass==r.pass)return &p;return nullptr;};
    auto copy = [&](ParsedProgramRef const& dst,ParsedProgramRef const& src) {
      if(dst.hasParameterBlob||src.hasParameterBlob||dst.inlineParameterRanges.size()!=7||src.inlineParameterRanges.size()!=7)return false;
      for(auto const& [name,a]:dst.inlineParameterRanges){auto it=src.inlineParameterRanges.find(name);if(it==src.inlineParameterRanges.end())return false;auto b=it->second;
        if(a.first>nodeSize||a.second>nodeSize-a.first||b.first>nodeSize||b.second>nodeSize-b.first||a.second%4||b.second%4)return false;
        if(a!=b)grassPatches.push_back({a.first,std::vector<uint8_t>(nodeData+b.first,nodeData+b.first+b.second),a.second});
      }return true;
    };
    for(auto const& key:keys){
      auto const& vv=byStage[0][key];auto const& ff=byStage[1][key];auto const& gg=byStage[2][key];auto const& hh=byStage[3][key];auto const& dd=byStage[4][key];
      if(vv.empty()||ff.empty()||gg.empty()||hh.empty()||dd.empty()){valid=false;break;}
      for(auto* v:vv){auto* f=exact(ff,*v);auto* g=exact(gg,*v);auto* h=exact(hh,*v);auto* d=exact(dd,*v);
        if(!f||!g||!h||!d){valid=false;why="nonidentical five-stage variant";break;}
        auto hp=parse(*h),dp=parse(*d);hp.constantBuffers.clear();auto reflection=ReflectionFrom(h->parameters,true);
        auto pair=Vivify::Dxbc::TranslateTriangleTessellation(hp,dp,&reflection);
        if(!pair.ok||pair.factorUniform!="_TessellationUniform"){valid=false;why="unproven tessellation factor: "+pair.error+" "+pair.factorUniform;break;}
        auto* vs=translate(*v);auto* fs=translate(*f);auto* gs=translate(*g);Vivify::Dxbc::GlslResult lowered;
        if(!vs||!fs||!gs||!Vivify::GrassLowering::Lower(*vs,*gs,lowered)){valid=false;why="unrecognized three-vertex grass kernel";break;}
        auto fragment=*fs;for(auto const& [from,to]:gs->renamedVaryings)RenameIdentifier(fragment.source,from,to);
        auto writes=DeclaredVaryings(lowered.source,"out");for(auto const& [name,_]:DeclaredVaryings(fragment.source,"in"))if(!writes.contains(name))valid=false;
        auto* gp=physical(*g);auto* fp=physical(*f);
        if(!valid||!gp||!fp||!copy(*v,*gp)||!copy(*f,*fp)){valid=false;why="unproven fragment or parameter bindings";break;}
        auto [at,n]=v->vertexChannels;static constexpr uint8_t expected[]={3,0,0,0,0,0,1,1,2,2,0,0,7,0,0,0};
        if(n!=sizeof(expected)||at>nodeSize||n>nodeSize-at||std::memcmp(nodeData+at,expected,n)!=0||!v->requirementsOffset||!f->requirementsOffset){valid=false;why="unrecognized vertex channel record";break;}
        // Channel 8 = UV4. Four mappings occupy exactly the old aligned size.
        grassPatches.push_back({at,{4,0,0,0,0,0,1,1,2,2,8,8,7,1,0,0}});
        grassPatches.push_back({v->requirementsOffset,{0,0,0,0}});grassPatches.push_back({f->requirementsOffset,{0,0,0,0}});
        // Unity 2019 also embeds the channel list and parameter names in
        // each subprogram. Move the actual geometry binding tail, retaining
        // the vertex channel prefix with the new UV4 marker.
        auto const& vt=decoded.programs[entryAt.at(v->blobIndex)].trailing;
        auto const& gt=decoded.programs[entryAt.at(g->blobIndex)].trailing;
        static constexpr uint32_t oldChannels[]={7,3,0,0,1,1,2,2};
        bool embedded=vt.size()>=sizeof(oldChannels)&&gt.size()>=8&&ReadU32(gt.data(),false)==0&&ReadU32(gt.data()+4,false)==0;
        for(size_t i=0;embedded&&i<8;i++)embedded=ReadU32(vt.data()+4*i,false)==oldChannels[i];
        if(!embedded){valid=false;why="unrecognized embedded binding layout";break;}
        std::vector<uint8_t> tail;for(uint32_t value:{0x107u,4u,0u,0u,1u,1u,2u,2u,8u,8u})for(int b=0;b<4;b++)tail.push_back(uint8_t(value>>(8*b)));
        tail.insert(tail.end(),gt.begin()+8,gt.end());
        int version=300;auto source=LinkStages(lowered,&fragment,nullptr,version);plans.push_back({v,f,g,std::move(source),version,std::move(tail)});fragmentsCovered.insert(f);
      }
      if(!valid)break;
      for(auto* f:ff)if(!fragmentsCovered.contains(f)){valid=false;why="fragment without vertex twin";}
      if(!valid)break;
    }
    std::vector<std::pair<size_t,size_t>> removed;
    if(valid&&!plans.empty()){
      for(auto const& [key,at]:shader.programMaskOffsets){auto mask=ReadU32(nodeData+at,false);if(mask!=62){valid=false;why="unexpected pass stage mask";break;}grassPatches.push_back({at,{6,0,0,0}});}
      for(auto const& [key,range]:shader.stageListRanges)if(std::get<2>(key)>=2&&std::get<2>(key)<=4){if(range.second<4){valid=false;break;}removed.push_back(range);grassPatches.push_back({range.first,{0,0,0,0},range.second});}
      if(removed.size()!=shader.programMaskOffsets.size()*3||removed.empty())valid=false;
    }
    if(valid&&!plans.empty()){
      // Remove only overlapping old stereo-remap writes; keep all other R76
      // behavior. Stage removal and copied binding records commit together.
      std::erase_if(patches,[&](auto const& p){for(auto [at,n]:removed)if(p.fileOffset>=at&&p.fileOffset<at+n)return true;for(auto const& g:grassPatches)if(p.fileOffset==g.fileOffset)return true;return false;});
      patches.insert(patches.end(),grassPatches.begin(),grassPatches.end());
      for(auto const& p:plans){if(!place(*p.v,p.source,p.version,&p.trailing)||!place(*p.f,p.source,p.version)){out.reason="grass placement failed";return out;}++out.variantsLinked;}
      out.grassBaked=true;out.tessellationUntranslated=false;
    }else{out.tessellationUntranslated=true;out.variantReasons.insert("uniform grass prebake refused: "+why);}
  }
  bool perspectiveEmpty = conversionOptions.nativePerspectiveDonor && !tessellation && !byStage[2].empty();
  if (perspectiveEmpty) {
    for (auto const& ref : refs) if (ref.stage < 0 || ref.stage > 2) perspectiveEmpty = false;
    for (auto const& program : decoded.programs) if (!program.raw && program.groupIndex == group &&
        program.programType != SerializedFileParse::kGpuProgramDX11VertexSM40 && program.programType != SerializedFileParse::kGpuProgramDX11VertexSM50 &&
        program.programType != SerializedFileParse::kGpuProgramDX11PixelSM40 && program.programType != SerializedFileParse::kGpuProgramDX11PixelSM50 &&
        program.programType != SerializedFileParse::kGpuProgramDX11GeometrySM40 && program.programType != SerializedFileParse::kGpuProgramDX11GeometrySM50) perspectiveEmpty = false;
  }
  if (perspectiveEmpty) for (auto const& key : keys) {
    auto const& vertices = byStage[0][key]; auto const& fragments = byStage[1][key]; auto const& geometries = byStage[2][key];
    if (vertices.empty()) { perspectiveEmpty = false; break; }
    if (geometries.empty()) continue; // ordinary passes retain their full native programs
    for (auto const* geometry : geometries) {
      auto const* translatedGeometry = translate(*geometry);
      if (!translatedGeometry || !GeometrySpecialization::EmptyForPerspective(translatedGeometry->source)) perspectiveEmpty = false;
    }
    for (auto const* vertex : vertices) {
      auto const* translatedVertex = translate(*vertex);
      if (!BestMatch(geometries, *vertex) || !translatedVertex || !GeometrySpecialization::SideEffectFreeVertex(translatedVertex->source)) perspectiveEmpty = false;
    }
    for (auto const* fragment : fragments) if (!BestMatch(geometries, *fragment)) perspectiveEmpty = false;
  }
  if (!out.grassBaked) for (auto const& key : keys) {
    auto const& vertices = byStage[0][key];
    auto const& fragments = byStage[1][key];
    auto const& geometries = byStage[2][key];
    auto const& hulls = byStage[3][key];
    auto const& domains = byStage[4][key];
    if (conversionOptions.uniformTriangleTessellation && (!hulls.empty() || !domains.empty())) {
      // Stage-local keywords (0.15.30). Unity compiles a keyword only into
      // the stages that use it: Lifelike's Bytesized/Grass has 16 vertex
      // variants but 8 of every other stage, the extra 8 adding a keyword
      // (GPU instancing) that no other stage carries. Requiring every
      // vertex variant to have an identical hull/domain/geometry/fragment
      // twin refused the whole shader, so the grass never tessellated. A
      // variant with a keyword that not all five stages compile is left
      // out of the pairing (it stays as it was: converted materials have
      // instancing turned off, so it is not drawn); the rest pair exactly.
      std::array<std::set<int>, 5> universe;
      std::array<std::vector<ParsedProgramRef const*> const*, 5> const all = {&vertices, &fragments, &geometries,
                                                                              &hulls, &domains};
      for (size_t stage = 0; stage < 5; ++stage)
        for (auto const* ref : *all[stage])
          for (auto keyword : ref->keywordIndices) universe[stage].insert(keyword);
      auto sharedByAll = [&](ParsedProgramRef const* ref) {
        for (auto keyword : ref->keywordIndices)
          for (auto const& stageKeywords : universe)
            if (!stageKeywords.contains(keyword)) return false;
        return true;
      };
      std::array<std::vector<ParsedProgramRef const*>, 5> pairable;
      for (size_t stage = 0; stage < 5; ++stage)
        for (auto const* ref : *all[stage])
          if (sharedByAll(ref)) pairable[stage].push_back(ref);
      auto const& vertices = pairable[0];
      auto const& fragments = pairable[1];
      auto const& geometries = pairable[2];
      auto const& hulls = pairable[3];
      auto const& domains = pairable[4];
      auto refuse = [&](std::string const& reason) {
        out.tessellationUntranslated = true;
        out.reason = "uniform triangle tessellation refused: " + reason;
        out.variantReasons.insert(out.reason);
        ++out.variantsRefused;
      };
      // Every stage must identify exactly the same authored variant. The
      // ordinary best-keyword fallback is not evidence for a five-stage pair.
      auto exact = [](auto const& candidates, ParsedProgramRef const& wanted) -> ParsedProgramRef const* {
        auto keywords = wanted.keywordIndices;
        std::sort(keywords.begin(), keywords.end());
        ParsedProgramRef const* result = nullptr;
        for (auto* candidate : candidates) {
          auto other = candidate->keywordIndices;
          std::sort(other.begin(), other.end());
          if (candidate->hardwareTier != wanted.hardwareTier || other != keywords) continue;
          if (result) return nullptr;
          result = candidate;
        }
        return result;
      };
      bool complete = !vertices.empty() && !fragments.empty() && !geometries.empty() && !hulls.empty() && !domains.empty();
      for (auto const* list : {&vertices, &fragments, &geometries, &hulls, &domains})
        for (auto const* ref : *list)
          for (auto const* stage : {&vertices, &fragments, &geometries, &hulls, &domains})
            complete &= exact(*stage, *ref) != nullptr;
      if (!complete) { refuse("missing, ambiguous or nonidentical five-stage variant"); return out; }
      auto parse = [&](ParsedProgramRef const& ref) {
        auto found = entryAt.find(ref.blobIndex);
        if (found == entryAt.end()) return Vivify::Dxbc::Program{};
        auto const& program = decoded.programs[found->second];
        if (program.raw) return Vivify::Dxbc::Program{};
        return Vivify::Dxbc::ParseProgram(program.code.data(), program.code.size());
      };
      auto feeds = [](auto const& outputs, auto const& inputs) {
        for (auto const& input : inputs) {
          if (input.systemValueType == 7) continue; // geometry primitive ID is generated by the raster pipeline
          bool found = false;
          for (auto const& output : outputs) {
            if (output.semanticName == input.semanticName && output.semanticIndex == input.semanticIndex &&
                output.componentType == input.componentType && output.systemValueType == input.systemValueType &&
                (output.mask & input.mask) == input.mask) found = true;
          }
          if (!found) return false;
        }
        return true;
      };
      for (auto const* vertex : vertices) {
        auto const* fragment = exact(fragments, *vertex);
        auto const* geometry = exact(geometries, *vertex);
        auto const* hull = exact(hulls, *vertex);
        auto const* domain = exact(domains, *vertex);
        auto const vp = parse(*vertex), hp = parse(*hull), dp = parse(*domain), gp = parse(*geometry), fp = parse(*fragment);
        auto const reflection = ReflectionFrom(hull->parameters, true);
        // Unity's actual stage parameter table is the binding authority.
        // RDEF, when retained, must not override its scalar name/address.
        auto reflectedHull = hp;
        reflectedHull.constantBuffers.clear();
        auto pair = Vivify::Dxbc::TranslateTriangleTessellation(reflectedHull, dp, &reflection);
        if (!pair.ok) { refuse(pair.error); return out; }
        if (!vp.ok || vp.stage != Vivify::Dxbc::Stage::Vertex || !gp.ok || gp.stage != Vivify::Dxbc::Stage::Geometry ||
            !fp.ok || fp.stage != Vivify::Dxbc::Stage::Pixel ||
            !feeds(vp.outputSignature, hp.inputSignature) || !feeds(dp.outputSignature, gp.inputSignature)) {
          refuse("vertex/hull or domain/geometry signature mismatch"); return out;
        }
        auto const* vs = translate(*vertex);
        auto const* fs = translate(*fragment);
        auto const* gs = translate(*geometry);
        if (!vs || !fs || !gs) { refuse("vertex, geometry or fragment translation failed"); return out; }
        // Lifelike's point-input geometry requires a point-producing TES on
        // GLES. A triangle TES can link but glDrawElements(GL_PATCHES) fails.
        // Leave Yoi Okashi and every triangle-input tessellation shader alone.
        if (shader.name == "Bytesized/Grass" && gs->source.find("layout(points) in;") != std::string::npos) {
          std::string const from = "layout(triangles, fractional_odd_spacing, cw) in;";
          auto at = pair.evaluation.source.find(from);
          if (at == std::string::npos) { refuse("unexpected grass tessellation topology"); return out; }
          pair.evaluation.source.replace(at, from.size(), "layout(triangles, fractional_odd_spacing, cw, point_mode) in;");
        }
        // Do not make an incomplete tessellation pipeline link by inventing
        // undefined fragment outputs, as the legacy partial fallback can do.
        auto fragmentSource = fs->source;
        for (auto const& [from, to] : gs->renamedVaryings) RenameIdentifier(fragmentSource, from, to);
        auto const writes = DeclaredVaryings(gs->source, "out");
        for (auto const& [name, _] : DeclaredVaryings(fragmentSource, "in"))
          if (!writes.contains(name)) { refuse("fragment varying has no geometry output"); return out; }
        int version = 320;
        auto const source = LinkStages(*vs, fs, gs, version, &pair);
        for (auto const* ref : {vertex, fragment, geometry, hull, domain})
          if (!place(*ref, source, version)) { refuse("could not atomically replace all five references"); return out; }
        ++out.variantsLinked;
        out.programsTranslated += 2;
      }
      out.tessellationTranslated = true;
      continue;
    }
    if (vertices.empty()) continue;
    if (perspectiveEmpty && !geometries.empty()) {
      auto const source = GeometrySpecialization::NativeEmptyProgram();
      for (auto const* vertex : vertices) {
        if (place(*vertex, source, 300)) ++out.variantsLinked;
        else ++out.variantsRefused;
      }
      for (auto const* fragment : fragments) if (!place(*fragment, source, 300)) ++out.variantsRefused;
      // Geometry refs retain their DirectX type; Unity skips that stage, as
      // in the existing geometry-drop path. This pass is provably empty.
      continue;
    }

    auto link = [&](ParsedProgramRef const& vertex, ParsedProgramRef const* fragment,
                    ParsedProgramRef const* geometry, std::string& source, int& version) {
      auto const* vs = translate(vertex, perspectiveEmpty);
      auto const* fs = fragment != nullptr ? translate(*fragment, perspectiveEmpty) : nullptr;
      auto const* gs = geometry != nullptr ? translate(*geometry, perspectiveEmpty) : nullptr;
      if (vs == nullptr || (fragment != nullptr && fs == nullptr) || (geometry != nullptr && gs == nullptr)) {
        return false;
      }
      source = LinkStages(*vs, fs, gs, version);
      if (ordinaryInstancePath && !geometry && instanceMode(vertex)==1) {
        bool const bindings = InstanceBindingsR123::Apply(source,version,vertex.parameters,fragment ? &fragment->parameters : nullptr);
        bool const abi = bindings && InstanceContractR126::Apply(source);
        if (!abi) incompleteInstanceBindings = true;
      }
      if (proceduralPath && !geometry && instanceMode(vertex)==2) {
        if (!ParticleContractR128::Apply(source,version,vertex.parameters,fragment ? &fragment->parameters : nullptr))
          incompleteParticleBindings = true;
      }
      return true;
    };

    // A geometry stage that returns at once unless the camera is
    // orthographic (AreaLit's light-mesh pass, which fills the light data
    // texture from the map's orthographic light camera) can never draw in the
    // headset's two-eye view. Its variant is linked single-view, geometry
    // stage and all (0.16.4): a two-eye program cannot draw into that
    // camera's plain texture, so the light texture stayed empty and every
    // surface it lights came out black (Through The Screen's floor and TV).
    // In the two-eye view the single-view program is not drawn at all, which
    // is what its geometry stage would have done there.
    auto orthographicOnly = [&](ParsedProgramRef const* geometry) {
      if (geometry == nullptr || conversionOptions.singleViewOnly) return false;
      auto const* gs = translate(*geometry, false, true);
      return gs != nullptr && GeometrySpecialization::EmptyForPerspective(gs->source);
    };
    auto linkSingleView = [&](ParsedProgramRef const& vertex, ParsedProgramRef const* fragment,
                              ParsedProgramRef const& geometry, std::string& source, int& version) {
      auto const* vs = translate(vertex, false, true);
      auto const* fs = fragment != nullptr ? translate(*fragment, false, true) : nullptr;
      auto const* gs = translate(geometry, false, true);
      if (vs == nullptr || (fragment != nullptr && fs == nullptr) || gs == nullptr) return false;
      source = LinkStages(*vs, fs, gs, version);
      return true;
    };

    // A geometry stage cannot run here: multiview forbids one, and some do
    // not translate at all. Rather than leave the whole variant on DirectX --
    // which is a grey stand-in, or nothing, on the headset -- its vertex and
    // fragment programs are linked without it. The geometry entries stay
    // DirectX, so Unity finds no geometry program it can run and draws the
    // pass without that stage: effects built on it (exploding triangles,
    // wireframes) come out as the plain mesh with the pass's own shading.
    // Fragment inputs only the geometry stage wrote read as zero.
    auto linkDroppingGeometry = [&](ParsedProgramRef const& vertex, ParsedProgramRef const* fragment,
                                    ParsedProgramRef const* geometry, std::string& source, int& version,
                                    bool& dropped) {
      dropped = false;
      bool const always = geometry != nullptr && dropGeometryForShader;
      if (!always && link(vertex, fragment, geometry, source, version)) return true;
      if (geometry == nullptr || viewYoinker || (!always && !conversionOptions.dropUntranslatableGeometry)) return false;
      auto const* vs = translate(vertex);
      auto const* fs = fragment != nullptr ? translate(*fragment) : nullptr;
      if (vs == nullptr || (fragment != nullptr && fs == nullptr)) return false;
      // A triangle-in, three-vertex geometry stage (wireframes) is done in the
      // vertex stage instead, on a mesh the mod prepares (0.15.55,
      // VivifyGeometryLowering.hpp). Anything else drops the stage as before.
      if (auto const* gs = translate(*geometry); gs != nullptr && fs != nullptr) {
        // R126F: V4 is withdrawn from the converter. Keep the existing
        // triangle lowering and translated GPU geometry donor route.
        auto lowered = Vivify::GeometryLowering::LowerTriangleGeometry(vs->source, gs->source);
        if (lowered.ok) {
          Vivify::Dxbc::GlslResult loweredVertex = *vs;
          loweredVertex.source = std::move(lowered.source);
          loweredVertex.version = std::max(vs->version, gs->version);
          Vivify::Dxbc::GlslResult renamedFragment = *fs;
          for (auto const& [from, to] : gs->renamedVaryings) RenameIdentifier(renamedFragment.source, from, to);
          source = LinkStages(loweredVertex, &renamedFragment, nullptr, version, nullptr, true);
          dropped = true;
          ++out.geometryLowered;
          return true;
        }
      }
      Vivify::Dxbc::GlslResult projected = *vs;
      if (!WithProjectedPosition(projected.source)) return false;
      // A stage that draws nothing outside some cameras (AreaLit's light
      // meshes, only in its orthographic light camera) keeps that check
      // (0.16.4, VivifyGeometryLowering.hpp).
      if (auto const* gs = translate(*geometry); gs != nullptr) {
        if (auto gate = Vivify::GeometryLowering::OpeningUniformReturn(gs->source);
            gate && Vivify::GeometryLowering::WithGate(projected.source, *gate)) {
          ++out.geometryGated;
        }
      }
      source = LinkStages(projected, fs, nullptr, version, nullptr, true);
      dropped = true;
      return true;
    };
    for (auto const* vertex : vertices) {
      std::string source;
      int version = 300;
      bool dropped = false;
      auto const* fragment = bestStageMatch(fragments, *vertex);
      auto const* geometry = bestStageMatch(geometries, *vertex);
      if ((ordinaryInstancePath || proceduralPath) && instanceMode(*vertex) && ((!fragments.empty() && !fragment) || (!geometries.empty() && !geometry))) {
        ++out.variantsRefused;
        (instanceMode(*vertex)==2 ? incompleteParticleBindings : incompleteInstanceBindings) = true; continue;
      }
      bool const single = orthographicOnly(geometry) && linkSingleView(*vertex, fragment, *geometry, source, version);
      if (single) ++out.geometryOrthographic;
      if ((!single && !linkDroppingGeometry(*vertex, fragment, geometry, source, version, dropped)) ||
          !place(*vertex, source, version)) {
        out.variantsRefused++;
        if(instanceMode(*vertex)==1) incompleteInstanceBindings=true;
        if(instanceMode(*vertex)==2) incompleteParticleBindings=true;
        continue;
      }
      out.variantsLinked++;
      if (dropped) out.geometryDropped++;
    }
    for (auto const* stageList : {&fragments, &geometries}) {
      for (auto const* ref : *stageList) {
        std::string source;
        int version = 300;
        bool dropped = false;
        auto const* vertex = bestStageMatch(vertices, *ref);
        if (stageList == &geometries) {
          if (vertex != nullptr && orthographicOnly(ref) &&
              linkSingleView(*vertex, bestStageMatch(fragments, *ref), *ref, source, version)) {
            place(*ref, source, version);
            continue;
          }
          // A geometry entry only takes a program that keeps its stage; one
          // that dropped it is left on DirectX, so Unity skips the stage.
          if (!dropGeometryForShader && vertex != nullptr &&
              link(*vertex, bestStageMatch(fragments, *ref), ref, source, version)) {
            place(*ref, source, version);
          }
          continue;
        }
        ParsedProgramRef const* geometry = bestStageMatch(geometries, *ref);
        bool const single = vertex != nullptr && orthographicOnly(geometry) &&
                            linkSingleView(*vertex, ref, *geometry, source, version);
        if (vertex == nullptr || (!single && !linkDroppingGeometry(*vertex, ref, geometry, source, version, dropped)) ||
            !place(*ref, source, version)) {
          out.variantsRefused++;
          if(instanceMode(*ref)==1) incompleteInstanceBindings=true;
          if(instanceMode(*ref)==2) incompleteParticleBindings=true;
        }
      }
    }
  }

  if (assigned.empty()) {
    // Nothing linked. Report the first translation failure, which is the
    // useful thing to know about a shader that stays on its stand-in.
    for (auto const& [blob, result] : translated) {
      if (!result.ok) {
        out.reason = result.error;
        break;
      }
    }
    if (out.reason.empty()) out.reason = tessellation ? "it uses tessellation" : "no variant could be linked";
    return out;
  }

  // Write the linked sources into the store.
  std::vector<SerializedFileParse::ShaderSubProgram> programs = std::move(decoded.programs);
  for (auto& program : added) programs.push_back(std::move(program));
  for (auto& program : programs) {
    if (program.groupIndex != group) continue;
    auto it = assigned.find(static_cast<uint32_t>(program.blobIndex));
    if (it == assigned.end()) continue;
    if (incompleteInstanceBindings && it->second.find("vivify:named-instancing-layout") != std::string::npos)
      it->second += "\n// vivify:incomplete-instancing-coverage\n";
    if (incompleteParticleBindings && it->second.find(ParticleContractR128::Marker)!=std::string::npos)
      it->second += "\n// vivify:incomplete-particle-coverage\n";
    program.code.assign(it->second.begin(), it->second.end());
    if (auto keys=assignedInstanceKeywords.find(static_cast<uint32_t>(program.blobIndex)); keys!=assignedInstanceKeywords.end()) {
      program.keywords=keys->second.first;
      program.localKeywords=keys->second.second;
    }
    if(auto tail=assignedTrailing.find(static_cast<uint32_t>(program.blobIndex));tail!=assignedTrailing.end())program.trailing=tail->second;
    // The 2019 GLES shader loader also consumes the compiled subprogram's
    // embedded binding names. R49 renamed GLSL and m_ParsedForm but not
    // these names, leaving the resolved eye sampler inconsistent.
    if (resolvedEyeGrab && !program.raw && program.blobVersion >= 201806140 &&
        program.blobVersion < 202012090) {
      for (auto const& grab : shader.grabTextures) {
        if (!NativeGrabFix::Candidate(shader.name,grab)) continue;
        auto const renamed = NativeGrabFix::ResolvedEyeName(grab,conversionOptions.singleViewStereoEye);
        if (it->second.find(renamed) != std::string::npos)
          NativeGrabFix::RenameEmbeddedBinding(program.trailing,grab,renamed);
      }
    }

    // The program's own header type follows the linked version, the same way
    // m_ParsedForm's does; the statistics described the DirectX program.
    int version = 300;
    if (it->second.find("#version 320 es") != std::string::npos) version = 320;
    else if (it->second.find("#version 310 es") != std::string::npos) version = 310;
    program.programType = GlesProgramTypeForVersion(version);
    program.stats.assign(program.stats.size(), 0u);
  }

  std::vector<int32_t> platforms = shader.platforms;
  platforms[static_cast<size_t>(group)] = SerializedFileParse::kShaderPlatformGLES3Plus;
  auto store = SerializedFileParse::EncodeShaderPrograms(platforms, programs, decoded.layouts);
  if (!store.ok) {
    out.reason = store.message;
    return out;
  }
  auto rebuilt = SerializedFileParse::BuildShaderObjectBody(nodeData, nodeSize, shader, platforms, store, patches);
  if (!rebuilt.ok) {
    out.reason = rebuilt.message;
    return out;
  }
  if (conversionOptions.namespaceEyeShaders || conversionOptions.namespaceSingleViewShaders ||
      conversionOptions.specializeImmutableMaterialFeatures) {
    std::string prefix;
    if (conversionOptions.namespaceEyeShaders || conversionOptions.namespaceSingleViewShaders) prefix = conversionOptions.nativePerspectiveDonor ?
        (perspectiveEmpty ? "__VivifyNativePerspective__/" : "__VivifyNativeOther__/") :
        conversionOptions.namespaceSingleViewShaders ? "__VivifyMono__/" :
        std::string(conversionOptions.singleViewBlit ? "__VivifyBlitEye" : "__VivifyEye") +
        std::to_string(conversionOptions.singleViewStereoEye) + "__/";
    if (conversionOptions.specializeImmutableMaterialFeatures) prefix += MaterialSpecialization::kPrefix;
    std::vector<size_t> offsets;
    if (!prefix.empty()) {
      if (shader.objectNameStringOffset) offsets.push_back(shader.objectNameStringOffset);
      if (shader.parsedFormNameStringOffset) offsets.push_back(shader.parsedFormNameStringOffset);
    }
    // A UsePass ("Sun/Eclipse/DRAWSPHERE") names another shader. In an
    // isolated donor that shader is renamed too, so a reference to it is
    // renamed with it, or Unity cannot resolve the pass and the whole shader
    // is unsupported: 42-flux's Sun/ShadedEclipse failed the renderer
    // preflight in every donor and blocked play (0.15.33). Only references to
    // shaders in this bundle; built-in shaders keep their names. The
    // immutable-material prefix is per shader, so a reference to the one
    // specialized shader is left alone.
    if ((conversionOptions.namespaceEyeShaders || conversionOptions.namespaceSingleViewShaders) &&
        !conversionOptions.specializeImmutableMaterialFeatures) {
      for (auto const& [useName, offset] : shader.usePasses) {
        size_t const slash = useName.rfind('/');
        if (slash == std::string::npos || slash == 0 || offset == 0) continue;
        std::string const target = useName.substr(0, slash);
        if (!bundleShaderNames.contains(target) || target == MaterialSpecialization::kShader) continue;
        offsets.push_back(offset);
      }
    }
    if (!prefix.empty() && offsets.empty()) { out.reason = "shader name fields could not be isolated"; return out; }
    // Grab pass texture names take the donor's suffix (see renameGrabTextures).
    std::set<size_t> suffixed, resolvedBindings;
    if (!grabSuffix.empty())
      for (size_t offset : shader.grabTextureNameOffsets) if (offset) { suffixed.insert(offset); offsets.push_back(offset); }
    // Scene-eye programs rename both the capture and GLSL sampler. Their
    // Unity binding table must use that same name, or the texture lookup can
    // still reference an unrelated/native binding. Scope to the five verified
    // red-capture shader families; leave all other conversion profiles alone.
    if (!grabSuffix.empty() && conversionOptions.namespaceEyeShaders &&
        conversionOptions.singleViewStereoEye >= 0 && !conversionOptions.singleViewBlit &&
        !conversionOptions.nativePerspectiveDonor) {
      for (auto const& [name,offset] : shader.alignedPassNameOffsets)
        if (hasGrab(name) && NativeGrabFix::Candidate(shader.name,name)) {
          suffixed.insert(offset); offsets.push_back(offset);
          if(resolvedEyeGrab)resolvedBindings.insert(offset);
        }
    }
    std::sort(offsets.begin(), offsets.end(), std::greater<size_t>());
    offsets.erase(std::unique(offsets.begin(), offsets.end()), offsets.end());
    // Name fields precede the replaced program store. Splice from back to
    // front, preserving four-byte alignment. RewriteSerializedFile updates
    // object byte sizes and offsets around the larger body afterwards.
    for (size_t absolute : offsets) {
      if (absolute < shader.bodyFileOffset) { out.reason = "invalid shader name offset"; return out; }
      size_t at = absolute - shader.bodyFileOffset;
      // Inline stereo/instance parameter records can change size even on
      // ordinary mesh shaders. All original name offsets must be rebased.
      {
        int64_t shift=0;for(auto const& patch:patches)if(patch.oldSize){
          if(patch.fileOffset<=absolute&&absolute-patch.fileOffset<patch.oldSize){out.reason="name lies in removed shader metadata";return out;}
          if(patch.fileOffset<absolute)shift+=int64_t(patch.bytes.size())-int64_t(patch.oldSize);
        }
        if(int64_t(at)+shift<0){out.reason="invalid rebased name";return out;}at=size_t(int64_t(at)+shift);
      }
      if (at > rebuilt.body.size() || rebuilt.body.size() - at < 4) { out.reason = "truncated shader name"; return out; }
      uint32_t length = 0;
      for (int i = 0; i != 4; ++i) length |= uint32_t(rebuilt.body[at + i]) << (i * 8);
      size_t const oldSpan = 4 + ((size_t(length) + 3) & ~size_t(3));
      if (oldSpan > rebuilt.body.size() - at || length > 65536) { out.reason = "invalid shader name length"; return out; }
      // Refuse to rename an unrelated aligned field after a metadata splice.
      if (absolute > nodeSize || oldSpan > nodeSize - absolute ||
          std::memcmp(nodeData + absolute, rebuilt.body.data() + at, 4 + length) != 0) {
        out.reason = "rebased shader name does not match source"; return out;
      }
      std::vector<uint8_t> replacement;
      bool const suffix = suffixed.contains(absolute);
      if (suffix && !hasGrab(std::string_view(reinterpret_cast<char const*>(rebuilt.body.data()+at+4),length))) {
        out.reason = "isolated grab binding offset did not resolve to an authored grab"; return out;
      }
      std::string const added = resolvedBindings.contains(absolute) ? NativeGrabFix::ResolvedEyeSuffix(conversionOptions.singleViewStereoEye) : suffix ? grabSuffix : prefix;
      if (added.size() > 65536 - length) { out.reason = "isolated shader name is too long"; return out; }
      uint32_t const newLength = static_cast<uint32_t>(added.size() + length);
      for (int i = 0; i != 4; ++i) replacement.push_back(static_cast<uint8_t>(newLength >> (i * 8)));
      if (!suffix) replacement.insert(replacement.end(), prefix.begin(), prefix.end());
      replacement.insert(replacement.end(), rebuilt.body.begin() + at + 4, rebuilt.body.begin() + at + 4 + length);
      if (suffix) replacement.insert(replacement.end(), added.begin(), added.end());
      while (replacement.size() % 4) replacement.push_back(0);
      rebuilt.body.erase(rebuilt.body.begin() + at, rebuilt.body.begin() + at + oldSpan);
      rebuilt.body.insert(rebuilt.body.begin() + at, replacement.begin(), replacement.end());
    }
  }
  out.converted = true;
  out.body = std::move(rebuilt.body);
  return out;
}

}  // namespace

ShaderConversion ConvertShadersToGles(std::string const& sourcePath,
                                      std::string const& destPath,
                                      ShaderConversionOptions const& options) {
  ShaderConversion conversion;
  // Tessellation is translated for isolated single-view scene donors: the
  // two explicit eyes, and (0.15.31) the mono donor that draws map-authored
  // texture cameras and the Replay mod's render camera, which uses the
  // camera's own matrices and nothing eye-specific.
  bool const tessellationEyeDonor = options.singleViewStereoEye >= 0 && options.singleViewStereoEye <= 1 &&
                                    options.namespaceEyeShaders;
  bool const tessellationMonoDonor = options.singleViewStereoEye < 0 && options.namespaceSingleViewShaders &&
                                     !options.namespaceEyeShaders;
  if (options.uniformTriangleTessellation && (!options.singleViewOnly ||
      !(tessellationEyeDonor || tessellationMonoDonor) || options.singleViewBlit ||
      options.nativePerspectiveDonor || options.dropGeometryStages || options.dropUntranslatableGeometry)) {
    conversion.status = Status::Corrupt;
    conversion.message = "uniform triangle tessellation requires an isolated single-view scene-eye donor with complete geometry";
    return conversion;
  }
  if (options.singleViewStereoEye < -1 || options.singleViewStereoEye > 1 ||
      (options.singleViewStereoEye >= 0 && !options.singleViewOnly) ||
      (options.namespaceEyeShaders && options.singleViewStereoEye < 0) ||
      (options.namespaceSingleViewShaders && (!options.singleViewOnly || options.singleViewStereoEye >= 0 || options.namespaceEyeShaders)) ||
      (options.singleViewBlit && options.singleViewStereoEye < 0) ||
      (options.nativePerspectiveDonor && (!options.namespaceEyeShaders || !options.singleViewOnly ||
                                        options.singleViewStereoEye != 0 || options.singleViewBlit || options.namespaceSingleViewShaders))) {
    conversion.status = Status::Corrupt;
    conversion.message = "singleViewStereoEye requires singleViewOnly and an eye index of 0 or 1";
    return conversion;
  }
  ArchiveHeader header;
  std::vector<DirectoryNode> nodes;
  std::vector<uint8_t> data;
  std::vector<TargetPlatformField> fields;
  Result result;
  if (!LoadAndScan(sourcePath, header, nodes, data, fields, result)) {
    conversion.status = result.status;
    conversion.message = result.message;
    return conversion;
  }

  // Retarget first: the platform field is a fixed-width int inside each file's
  // header, so it can be written before anything moves, and doing it here means
  // a bundle whose shaders all refuse still comes out loadable.
  int retargeted = 0;
  for (auto const& field : fields) {
    if (field.value == kBuildTargetAndroid) continue;
    WriteU32(data.data() + field.offset, static_cast<uint32_t>(kBuildTargetAndroid),
             field.bigEndian);
    retargeted++;
  }

  constexpr size_t kMaxLoggedRefusals = 8;
  std::vector<SerializedFileParse::FileReport> safety;
  bool immutableBundle = options.specializeImmutableMaterialFeatures;
  if (immutableBundle) {
    safety.resize(nodes.size());
    for (size_t i = 0; i < nodes.size(); ++i) {
      if (nodes[i].offset > data.size() || nodes[i].size > data.size() - nodes[i].offset) {
        immutableBundle = false; continue;
      }
      safety[i] = SerializedFileParse::InspectSerializedFile(data.data() + nodes[i].offset, nodes[i].size, true);
      if (safety[i].isSerializedFile) immutableBundle &= safety[i].parsed && safety[i].immutableMaterialSafetyRead;
      else if (!nodes[i].path.ends_with(".resS") && !nodes[i].path.ends_with(".resource")) immutableBundle = false;
    }
  }
  auto progress=[&](size_t node,size_t done,size_t total){
    if(options.progress)try{options.progress(node,nodes.size(),done,total);}catch(...){}
  };
  int filesRewritten = 0;
  for (size_t index = 0; index < nodes.size(); index++) {
    if (nodes[index].offset > data.size() ||
        nodes[index].size > data.size() - nodes[index].offset) {
      conversion.status = Status::Corrupt;
      conversion.message = "directory node '" + nodes[index].path + "' points outside the data";
      return conversion;
    }
    uint8_t const* const nodeData = data.data() + nodes[index].offset;
    size_t const nodeSize = static_cast<size_t>(nodes[index].size);

    auto file = options.specializeImmutableMaterialFeatures ? std::move(safety[index]) :
                SerializedFileParse::InspectSerializedFile(nodeData, nodeSize);
    if (!file.isSerializedFile) continue;
    if(options.ttsMobileTargets && !options.renameArchiveFiles)
      SerializedFileParse::ApplyTtsMobileTargets(data.data()+nodes[index].offset,nodeSize);

    // Make the block-compressed textures readable before anything moves.
    //
    // m_IsReadable is a single serialized byte in a fixed-width field, so it is
    // written where it sits: the object does not change size, nothing after it
    // moves, and a bundle whose shaders all refuse still comes out with usable
    // textures. Without the flag Unity drops each texture's CPU copy after
    // upload, and the mod's on-device decoder is left asking for bytes that are
    // no longer there -- which is how converted levels came to render black.
    for (auto const& texture : file.textures) {
      if (options.wireframeOnly || !SerializedFileParse::TextureFormatNeedsDecodingOnQuest(texture.textureFormat)) continue;
      conversion.texturesSeen++;
      if (texture.streamed) conversion.texturesStreamed++;
      if (!texture.isReadablePresent || texture.isReadable) continue;
      size_t const at = nodes[index].offset + texture.isReadableFileOffset;
      if (at >= data.size()) continue;
      // Only a byte that currently reads as a bool is touched. Anything else
      // means the field was not where the type tree said it was, and writing
      // over it would corrupt the texture.
      if (data[at] > 1) continue;
      data[at] = 1;
      conversion.texturesMarkedReadable++;
    }

    // Meshes readable where a geometry stage may be lowered into the vertex
    // stage (0.15.55): the mod rebuilds such a mesh per triangle at run time,
    // which needs its CPU copy. Only in a file that has geometry programs to
    // lower, since a readable mesh keeps that copy in memory.
    if ((options.dropGeometryStages || options.dropUntranslatableGeometry) && !file.meshes.empty()) {
      bool geometryHere = false;
      for (auto const& shader : file.shaders) {
        if (geometryHere) break;
        auto const decodedHere = SerializedFileParse::DecodeShaderPrograms(nodeData, nodeSize, shader);
        if (!decodedHere.ok) continue;
        for (auto const& program : decodedHere.programs) {
          if (!program.raw && (program.programType == SerializedFileParse::kGpuProgramDX11GeometrySM40 ||
                               program.programType == SerializedFileParse::kGpuProgramDX11GeometrySM50)) {
            geometryHere = true;
            break;
          }
        }
      }
      if (geometryHere) {
        for (auto const& mesh : file.meshes) {
          if (mesh.readable) continue;
          size_t const at = nodes[index].offset + mesh.fileOffset;
          if (at >= data.size() || data[at] > 1) continue;
          data[at] = 1;
          conversion.meshesMarkedReadable++;
        }
      }
    }

    if (file.shaders.empty()) continue;

    std::set<std::string> bundleShaderNames;
    for (auto const& shader : file.shaders) if (!shader.name.empty()) bundleShaderNames.insert(shader.name);
    std::vector<SerializedFileParse::ObjectEdit> edits;
    std::set<int64_t> bakedGrassIds;
    size_t shaderIndex=0;
    for (auto const& shader : file.shaders) {
      progress(index,shaderIndex++,file.shaders.size());
      if (options.wireframeOnly && !(options.selectedGeometryDonorNames.empty()?WireframePolicy::Shader(shader.name):options.selectedGeometryDonorNames.contains(shader.name))) continue;
      conversion.shadersSeen++;
      if(options.wireframeOnly && !options.selectedGeometryDonorNames.empty() && !shader.usePasses.empty()) {
        // A selected shader-only bundle cannot promise a renamed UsePass
        // dependency was selected and linked. Keep the authored native path.
        ++conversion.shadersRefused;continue;
      }
      bool alreadyRuns = false;
      for (int32_t platform : shader.platforms) {
        if (SerializedFileParse::ShaderPlatformRunsOnQuest(platform)) alreadyRuns = true;
      }
      if (alreadyRuns) {
        if (options.namespaceEyeShaders || options.namespaceSingleViewShaders) {
          conversion.shadersRefused++;
          conversion.refusals.push_back(shader.name + ": isolated eye donors require a DirectX source shader");
          continue;
        }
        conversion.shadersLeftAlone++;
        continue;
      }

      if (shader.parsedFormRead) {
        auto shaderOptions = options;
        int matchingMaterials = 0;
        bool profile = immutableBundle && shader.name == MaterialSpecialization::kShader && shader.materialPropertiesRead;
        if (profile) for (auto const& [name, _] : MaterialSpecialization::kFlags)
          profile &= shader.floatMaterialProperties.contains(std::string(name));
        if (profile) for (auto const& material : file.materialFeatures) {
          if (material.shaderPathID != shader.pathID) continue;
          ++matchingMaterials;
          profile &= MaterialSpecialization::Matches(material.floats);
        }
        shaderOptions.specializeImmutableMaterialFeatures = profile && matchingMaterials > 0;
        auto linked = ConvertThroughParsedForm(nodeData, nodeSize, shader, shaderOptions, bundleShaderNames);
        conversion.variantsLinked += linked.variantsLinked;
        conversion.variantsRefused += linked.variantsRefused;
        conversion.stereoVariantsRemapped += linked.stereoRemapped;
        conversion.stereoVariantsSplit += linked.stereoSplit;
        conversion.geometryStagesDropped += linked.geometryDropped;
        conversion.geometryStagesLowered += linked.geometryLowered;
        conversion.geometryStagesGated += linked.geometryGated;
        conversion.geometryOrthographicSingleView += linked.geometryOrthographic;
        conversion.variantsSkipped += linked.variantsSkipped;
        conversion.tessellationShadersUntranslated += linked.tessellationUntranslated ? 1 : 0;
        for (auto const& reason : linked.variantReasons) {
          if (conversion.variantRefusals.size() >= kMaxLoggedRefusals * 2) break;
          conversion.variantRefusals.push_back(
              (shader.name.empty() ? ("shader@" + std::to_string(shader.pathID)) : shader.name) + ": " + reason);
        }
        if (!linked.converted) {
          conversion.shadersRefused++;
          if (conversion.refusals.size() < kMaxLoggedRefusals) {
            conversion.refusals.push_back(
                (shader.name.empty() ? ("shader@" + std::to_string(shader.pathID)) : shader.name) + ": " +
                linked.reason);
          }
          if (options.uniformTriangleTessellation && linked.tessellationUntranslated) {
            conversion.status = Status::Corrupt;
            conversion.message = "requested tessellation donor refused atomically: " + linked.reason;
            return conversion;
          }
          continue;
        }
        if (options.wireframeOnly && !options.selectedGeometryDonorNames.empty() &&
            (linked.variantsRefused || linked.geometryDropped || linked.geometryLowered)) {
          ++conversion.shadersRefused;
          continue; // keep original Windows object: never expose partial geometry donors
        }
        if(linked.grassBaked){bakedGrassIds.insert(shader.pathID);conversion.grassBakedShaderNames.push_back(shader.name);}
        edits.push_back({shader.pathID, std::move(linked.body)});
        conversion.shadersTranslated++;
        conversion.shadersLinked++;
        conversion.tessellationShadersTranslated += linked.tessellationTranslated ? 1 : 0;
        if (linked.tessellationTranslated) conversion.tessellationShaderNamesTranslated.push_back(shader.name);
        if (shaderOptions.specializeImmutableMaterialFeatures) ++conversion.immutableMaterialShaders;
        conversion.programsTranslated += linked.programsTranslated;
        continue;
      }

      if (options.singleViewStereoEye >= 0 || options.namespaceSingleViewShaders) {
        // Without the parsed form, there is no reliable stereo-keyword
        // information. Guessing would silently give both eyes eye zero.
        conversion.shadersRefused++;
        if (conversion.refusals.size() < kMaxLoggedRefusals)
          conversion.refusals.push_back(shader.name + ": eye-specific conversion requires parsed shader variants");
        continue;
      }
      auto decoded = SerializedFileParse::DecodeShaderPrograms(nodeData, nodeSize, shader);
      if (!decoded.ok || decoded.programs.empty()) {
        conversion.shadersRefused++;
        if (conversion.refusals.size() < kMaxLoggedRefusals) {
          conversion.refusals.push_back(
              (shader.name.empty() ? ("shader@" + std::to_string(shader.pathID)) : shader.name) + ": " +
              (decoded.message.empty() ? "no programs decoded" : decoded.message));
        }
        continue;
      }

      std::string reason;
      int translatedHere = 0;
      if (!TranslateShaderPrograms(decoded.programs, translatedHere, reason)) {
        conversion.shadersRefused++;
        if (conversion.refusals.size() < kMaxLoggedRefusals) {
          conversion.refusals.push_back(
              (shader.name.empty() ? ("shader@" + std::to_string(shader.pathID)) : shader.name) + ": " + reason);
        }
        continue;
      }

      std::vector<int32_t> platforms(shader.platforms.size(),
                                     SerializedFileParse::kShaderPlatformGLES3Plus);
      auto store = SerializedFileParse::EncodeShaderPrograms(platforms, decoded.programs, decoded.layouts);
      auto rebuilt = SerializedFileParse::BuildShaderObjectBody(nodeData, nodeSize, shader,
                                                                platforms, store);
      if (!rebuilt.ok) {
        conversion.shadersRefused++;
        if (conversion.refusals.size() < kMaxLoggedRefusals) {
          conversion.refusals.push_back(
              (shader.name.empty() ? ("shader@" + std::to_string(shader.pathID)) : shader.name) + ": " +
              rebuilt.message);
        }
        continue;
      }
      edits.push_back({shader.pathID, std::move(rebuilt.body)});
      conversion.shadersTranslated++;
      conversion.programsTranslated += translatedHere;
    }

    progress(index,file.shaders.size(),file.shaders.size());
    if(!bakedGrassIds.empty()){
      std::set<int64_t> wanted;for(auto const& [go,link]:file.renderLinks)for(auto m:link.materials){auto it=file.materialShaders.find(m);if(it!=file.materialShaders.end()&&bakedGrassIds.contains(it->second)&&link.mesh)wanted.insert(link.mesh);}
      for(auto const& mesh:file.meshes) {
        if(!wanted.contains(mesh.pathID)||!mesh.present||mesh.fileOffset>=nodeSize)continue;
        // The large grass sources are streamed PC vertex data. On Quest the
        // readable flag alone is insufficient: own the exact bytes inline.
        // Donors are only shader assets and never bake their meshes.
        if(!options.renameArchiveFiles && mesh.streamSize && mesh.streamFieldSize && mesh.vertexBytesOffset &&
           mesh.bodyOffset<=nodeSize && mesh.bodySize<=nodeSize-mesh.bodyOffset &&
           mesh.streamFieldOffset+mesh.streamFieldSize<=mesh.bodySize &&
           mesh.vertexBytesOffset+4<=mesh.streamFieldOffset && mesh.fileOffset>=mesh.bodyOffset &&
           mesh.fileOffset-mesh.bodyOffset<mesh.vertexBytesOffset && mesh.streamPath.starts_with("archive:/")) {
          auto slash=mesh.streamPath.rfind('/');auto leaf=mesh.streamPath.substr(slash+1);
          auto stream=std::find_if(nodes.begin(),nodes.end(),[&](auto const& n){return n.path==leaf;});
          if(stream!=nodes.end() && leaf.ends_with(".resS") && stream->offset<=data.size() &&
             stream->size<=data.size()-stream->offset && mesh.streamOffset<=stream->size &&
             mesh.streamSize<=stream->size-mesh.streamOffset && mesh.streamSize%4==0) {
            auto* p=nodeData+mesh.bodyOffset;
            std::vector<uint8_t> body(p,p+mesh.bodySize);
            // Preserve the serialized offset/size field widths, replace only
            // the aligned path and zero the preceding fields.
            auto pathBytes=(mesh.streamPath.size()+3)&~size_t(3);
            if(mesh.streamFieldSize==pathBytes+12 || mesh.streamFieldSize==pathBytes+16) {
              auto emptySize=mesh.streamFieldSize-pathBytes;
              body.erase(body.begin()+mesh.streamFieldOffset,body.begin()+mesh.streamFieldOffset+mesh.streamFieldSize);
              body.insert(body.begin()+mesh.streamFieldOffset,emptySize,0);
              WriteU32(body.data()+mesh.vertexBytesOffset,mesh.streamSize,false);
              auto start=data.begin()+stream->offset+mesh.streamOffset;
              body.insert(body.begin()+mesh.vertexBytesOffset+4,start,start+mesh.streamSize);
              body[mesh.fileOffset-mesh.bodyOffset]=1;
              edits.push_back({mesh.pathID,std::move(body)});
              ++conversion.meshesMarkedReadable; ++conversion.grassStreamsInlined;
              continue;
            }
          }
        }
        if(!mesh.readable && nodeData[mesh.fileOffset]==0){data[nodes[index].offset+mesh.fileOffset]=1;++conversion.meshesMarkedReadable;}
      }
    }
    if (options.exposeRenderDependencies) {
      std::vector<int64_t> translated;
      for (auto const& edit : edits) if(std::any_of(file.shaders.begin(),file.shaders.end(),[&](auto const& shader){return shader.pathID==edit.pathID;})) translated.push_back(edit.pathID);
      auto dependencies = SerializedFileParse::ExposeRenderDependencies(nodeData, nodeSize, translated);
      if (!dependencies.ok) {
        conversion.status = Status::Corrupt;
        conversion.message = "render dependency lookup could not be safely extended in '" + nodes[index].path + "'";
        return conversion;
      }
      conversion.renderDependencyEntries += dependencies.added;
      for (auto& edit : dependencies.edits) edits.push_back(std::move(edit));
    }
    if (edits.empty()) continue;
    auto rewritten = SerializedFileParse::RewriteSerializedFile(nodeData, nodeSize, edits);
    if (!rewritten.ok) {
      conversion.status = Status::Corrupt;
      conversion.message = "could not rebuild '" + nodes[index].path + "': " + rewritten.message;
      return conversion;
    }
    if (!ReplaceNodeData(nodes, data, index, rewritten.data)) {
      conversion.status = Status::Corrupt;
      conversion.message = "could not relay the archive around a rebuilt '" + nodes[index].path + "'";
      return conversion;
    }
    filesRewritten++;
  }

  // A companion build loaded beside the main one (the single-view shaders for
  // blits) must not share its internal file names: Unity refuses a second
  // bundle holding the same files. Each "CAB-<hash>" gets the first hex digit
  // of its hash changed, the same way for the file and its .resS, keeping
  // every length. Texture streams still name the old .resS, so a renamed
  // bundle is only good for its shaders and materials, which is all a
  // companion is loaded for.
  if (options.renameArchiveFiles) {
    for (auto& node : nodes) {
      size_t const at = node.path.find("CAB-");
      if (at == std::string::npos || at + 4 >= node.path.size()) continue;
      char& c = node.path[at + 4];
      // Distinct namespaces for ordinary companions, left and right eye.
      // They must all coexist with the main bundle and with one another.
      int const steps = options.nativePerspectiveDonor ? 7 : options.singleViewStereoEye >= 0 ? options.singleViewStereoEye + (options.singleViewBlit ? 5 : 2) :
                        (options.namespaceSingleViewShaders ? 4 : 1);
      for (int i = 0; i < steps; ++i)
        c = c == 'f' ? '0' : (c == '9' ? 'a' : static_cast<char>(c + 1));
    }
  }

  // Nothing to retarget and nothing translated means the bundle already runs
  // here; writing a byte-for-byte copy of it would only cost storage on the
  // headset and hide that fact from the caller.
  if (retargeted == 0 && conversion.shadersTranslated == 0 && conversion.texturesMarkedReadable == 0) {
    conversion.status = Status::AlreadyAndroid;
    conversion.message =
        conversion.shadersRefused > 0
            ? "already targets Android; " + std::to_string(conversion.shadersRefused) +
                  " shader(s) could not be translated and were left as they were"
            : "already targets Android and has no DirectX shaders to translate";
    return conversion;
  }

  progress(nodes.size(),0,0); // shader work complete; writing the converted bundle
  if (!WriteConverted(destPath, header, nodes, data, result)) {
    conversion.status = result.status;
    conversion.message = result.message;
    return conversion;
  }

  conversion.status = Status::Success;
  conversion.outputBytes = result.outputBytes;
  conversion.message = "translated " + std::to_string(conversion.shadersTranslated) + " of " +
                       std::to_string(conversion.shadersSeen) + " shader(s) (" +
                       std::to_string(conversion.programsTranslated) + " program(s)) across " +
                       std::to_string(filesRewritten) + " serialized file(s); " +
                       std::to_string(conversion.shadersLeftAlone) + " already ran here, " +
                       std::to_string(conversion.shadersRefused) + " left as they were; " +
                       std::to_string(conversion.texturesMarkedReadable) + " of " +
                       std::to_string(conversion.texturesSeen) +
                       " block-compressed texture(s) marked readable (" +
                       std::to_string(conversion.texturesStreamed) + " streamed)";
  if (conversion.tessellationShadersUntranslated)
    conversion.message += "; " + std::to_string(conversion.tessellationShadersUntranslated) +
                          " shader(s) retain untranslated tessellation stages";
  return conversion;
}

ShaderMerge MergeShadersInto(std::string const& questPath, std::string const& donorPath,
                             std::vector<std::string> const& names, std::string const& destPath) {
  ShaderMerge merge;
  std::set<std::string> const wanted(names.begin(), names.end());

  // The donor's translated shaders, by name: body bytes, where its object
  // references sit in them, and the Unity version of the file they came from.
  struct DonorShader {
    std::vector<uint8_t> body;
    std::vector<size_t> pptrs;  // body-relative
    std::string unityVersion;
  };
  std::map<std::string, DonorShader> donors;
  std::map<std::string, std::string> donorProblems;
  {
    ArchiveHeader header;
    std::vector<DirectoryNode> nodes;
    std::vector<uint8_t> data;
    std::vector<TargetPlatformField> fields;
    Result result;
    if (!LoadAndScan(donorPath, header, nodes, data, fields, result)) {
      merge.status = result.status;
      merge.message = "the converted PC bundle could not be read: " + result.message;
      return merge;
    }
    for (auto const& node : nodes) {
      if (node.offset > data.size() || node.size > data.size() - node.offset) continue;
      uint8_t const* const nodeData = data.data() + node.offset;
      size_t const nodeSize = static_cast<size_t>(node.size);
      auto file = SerializedFileParse::InspectSerializedFile(nodeData, nodeSize);
      if (!file.isSerializedFile) continue;
      for (auto const& shader : file.shaders) {
        if (!wanted.contains(shader.name) || donors.contains(shader.name)) continue;
        bool runs = false;
        for (int32_t platform : shader.platforms) {
          if (SerializedFileParse::ShaderPlatformRunsOnQuest(platform)) runs = true;
        }
        if (!runs) {
          donorProblems[shader.name] = "it did not translate in the PC bundle";
          continue;
        }
        // A split build's plain variants are single-view, which the headset's
        // two-eye pass draws nothing with (0.14.8's merged kaleidoscope). The
        // donor has to be converted without the split.
        if (std::find(shader.keywordNames.begin(), shader.keywordNames.end(), "STEREO_MULTIVIEW_ON") !=
            shader.keywordNames.end()) {
          donorProblems[shader.name] = "the PC build was converted with the stereo split; merging needs one without";
          continue;
        }
        auto const decoded = SerializedFileParse::DecodeShaderPrograms(nodeData, nodeSize, shader);
        bool hasProgram = false;
        for (auto const& program : decoded.programs) {
          if (!program.raw) hasProgram = true;
        }
        if (!decoded.ok || !hasProgram) {
          donorProblems[shader.name] = "it has no programs in the PC bundle either";
          continue;
        }
        if (shader.bodyFileOffset > nodeSize || shader.bodySize > nodeSize - shader.bodyFileOffset) continue;
        DonorShader donor;
        donor.unityVersion = file.unityVersion;
        donor.body.assign(nodeData + shader.bodyFileOffset, nodeData + shader.bodyFileOffset + shader.bodySize);
        bool fits = true;
        for (size_t at : shader.pptrFileOffsets) {
          if (at < shader.bodyFileOffset || at - shader.bodyFileOffset + 12 > donor.body.size()) {
            fits = false;
            break;
          }
          donor.pptrs.push_back(at - shader.bodyFileOffset);
        }
        if (!fits) {
          donorProblems[shader.name] = "its object references could not be located";
          continue;
        }
        donorProblems.erase(shader.name);
        donors.emplace(shader.name, std::move(donor));
      }
    }
  }

  ArchiveHeader header;
  std::vector<DirectoryNode> nodes;
  std::vector<uint8_t> data;
  std::vector<TargetPlatformField> fields;
  Result result;
  if (!LoadAndScan(questPath, header, nodes, data, fields, result)) {
    merge.status = result.status;
    merge.message = "the Quest bundle could not be read: " + result.message;
    return merge;
  }
  std::set<std::string> handled;
  for (size_t index = 0; index < nodes.size(); index++) {
    if (nodes[index].offset > data.size() || nodes[index].size > data.size() - nodes[index].offset) continue;
    uint8_t const* const nodeData = data.data() + nodes[index].offset;
    size_t const nodeSize = static_cast<size_t>(nodes[index].size);
    auto file = SerializedFileParse::InspectSerializedFile(nodeData, nodeSize);
    if (!file.isSerializedFile) continue;
    std::vector<SerializedFileParse::ObjectEdit> edits;
    std::vector<std::string> editNames;
    for (auto const& shader : file.shaders) {
      if (!wanted.contains(shader.name) || handled.contains(shader.name)) continue;
      handled.insert(shader.name);
      auto donor = donors.find(shader.name);
      if (donor == donors.end()) {
        auto problem = donorProblems.find(shader.name);
        merge.skipped.push_back(shader.name + ": " +
                                (problem != donorProblems.end() ? problem->second : "not in the PC bundle"));
        continue;
      }
      if (donor->second.unityVersion != file.unityVersion) {
        merge.skipped.push_back(shader.name + ": the PC bundle was built with Unity " +
                                donor->second.unityVersion + ", the Quest bundle with " + file.unityVersion);
        continue;
      }
      // The donor's references name objects of the PC bundle. Built from the
      // same source, the Quest shader references the same things (its default
      // textures, its fallback) in the same order, so when the counts agree
      // the Quest shader's own references are carried over; otherwise they are
      // cleared, which loses a default texture but never points at the wrong
      // object.
      std::vector<uint8_t> body = donor->second.body;
      bool const sameReferences = shader.pptrFileOffsets.size() == donor->second.pptrs.size();
      for (size_t i = 0; i < donor->second.pptrs.size(); i++) {
        auto const at = body.begin() + static_cast<std::ptrdiff_t>(donor->second.pptrs[i]);
        size_t const from = sameReferences ? shader.pptrFileOffsets[i] : 0;
        if (sameReferences && from + 12 <= nodeSize) {
          std::copy_n(nodeData + from, 12, at);
        } else {
          std::fill_n(at, 12, 0);
        }
      }
      if (!sameReferences && !donor->second.pptrs.empty()) {
        merge.notes.push_back(shader.name + ": merged, but its " + std::to_string(donor->second.pptrs.size()) +
                                " object reference(s) were cleared (the Quest shader has " +
                                std::to_string(shader.pptrFileOffsets.size()) + ")");
      }
      edits.push_back({shader.pathID, std::move(body)});
      editNames.push_back(shader.name);
    }
    if (edits.empty()) continue;
    auto rewritten = SerializedFileParse::RewriteSerializedFile(nodeData, nodeSize, edits);
    if (!rewritten.ok) {
      merge.status = Status::Corrupt;
      merge.message = "could not rebuild '" + nodes[index].path + "': " + rewritten.message;
      return merge;
    }
    // Read the merged shaders back through the Quest file's own type tree: a
    // body that does not fit it must never reach Unity.
    auto check = SerializedFileParse::InspectSerializedFile(rewritten.data.data(), rewritten.data.size());
    for (auto const& name : editNames) {
      bool ok = false;
      for (auto const& shader : check.shaders) {
        if (shader.name != name) continue;
        for (int32_t platform : shader.platforms) {
          if (SerializedFileParse::ShaderPlatformRunsOnQuest(platform)) ok = true;
        }
        if (ok && !SerializedFileParse::DecodeShaderPrograms(rewritten.data.data(), rewritten.data.size(), shader).ok) {
          ok = false;
        }
      }
      if (!ok) {
        merge.status = Status::Corrupt;
        merge.message = "the merged '" + name + "' does not read back from the Quest bundle";
        return merge;
      }
    }
    if (!ReplaceNodeData(nodes, data, index, rewritten.data)) {
      merge.status = Status::Corrupt;
      merge.message = "could not relay the archive around a rebuilt '" + nodes[index].path + "'";
      return merge;
    }
    merge.merged += static_cast<int>(editNames.size());
    merge.mergedNames.insert(merge.mergedNames.end(), editNames.begin(), editNames.end());
  }
  for (auto const& name : wanted) {
    if (!handled.contains(name)) merge.skipped.push_back(name + ": not in the Quest bundle");
  }

  if (merge.merged == 0) {
    merge.status = Status::Corrupt;
    merge.message = "no shader could be merged";
    return merge;
  }
  if (!WriteConverted(destPath, header, nodes, data, result)) {
    merge.status = result.status;
    merge.message = result.message;
    return merge;
  }
  merge.status = Status::Success;
  merge.outputBytes = result.outputBytes;
  merge.message = "merged " + std::to_string(merge.merged) + " of " + std::to_string(wanted.size()) +
                  " shader(s) from the PC bundle into the Quest bundle";
  return merge;
}

AuthoredBc6hCube ExtractAuthoredBc6hCube(std::string const& bundlePath,std::string_view name){
  ArchiveHeader header;std::vector<DirectoryNode> nodes;std::vector<StorageBlock> blocks;
  std::vector<uint8_t> data;Result result;FileSource source;
  if(!source.Open(bundlePath,result)||!ParseArchive(source,header,blocks,nodes,result))return {};
  // The known Wasteland donor is small. Never unpack an arbitrary huge archive
  // on the main thread for an optional model dependency.
  uint64_t total=0;for(auto const& b:blocks)total+=b.uncompressedSize;
  if(total>64ull*1024*1024||!ReadBlocks(source,header,blocks,data,result))return {};
  AuthoredBc6hCube found;
  for(auto const& node:nodes){
    if(node.offset>=data.size()||node.size>data.size()-node.offset)continue;
    for(auto const& cube:SerializedFileParse::InspectCubemaps(data.data()+node.offset,node.size)){
      if(cube.name!=name)continue;
      if(!found.bytes.empty()||cube.textureFormat!=24||cube.imageCount!=6||cube.width!=cube.height||cube.width<=0||cube.width>512||cube.mipCount<=0||cube.mipCount>10)return {};
      size_t faceBytes=0;int w=cube.width;
      for(int mip=0;mip<cube.mipCount;++mip){faceBytes+=size_t((w+3)/4)*size_t((w+3)/4)*16;if(w==1&&mip+1<cube.mipCount)return {};w=std::max(1,w/2);}
      if(cube.completeImageSize!=faceBytes)return {};
      size_t const bytes=faceBytes*6;uint64_t offset=0;
      if(cube.streamed){
        if(cube.streamDataSize!=bytes)return {};
        auto slash=cube.streamDataPath.find_last_of('/');auto leaf=cube.streamDataPath.substr(slash==std::string::npos?0:slash+1);
        DirectoryNode const* stream=nullptr;
        for(auto const& candidate:nodes)if(candidate.path==leaf){if(stream)return {};stream=&candidate;}
        if(!stream||stream->offset>=data.size()||stream->size>data.size()-stream->offset||cube.streamDataOffset>stream->size||bytes>stream->size-cube.streamDataOffset)return {};
        offset=stream->offset+cube.streamDataOffset;
      }else{
        if(cube.imageDataSize!=bytes||cube.imageDataFileOffset>node.size||bytes>node.size-cube.imageDataFileOffset)return {};
        offset=node.offset+cube.imageDataFileOffset;
      }
      if(offset>data.size()||bytes>data.size()-offset)return {};
      found.width=cube.width;found.mipCount=cube.mipCount;found.bytes.assign(data.begin()+offset,data.begin()+offset+bytes);
    }
  }
  return found;
}

AuthoredStarTexture ExtractAuthoredStarTexture(std::string const& bundlePath) {
  ArchiveHeader header; std::vector<DirectoryNode> nodes; std::vector<StorageBlock> blocks;
  std::vector<uint8_t> data; Result result; FileSource source;
  if (!source.Open(bundlePath,result) || !ParseArchive(source,header,blocks,nodes,result)) return {};
  uint64_t total=0; for (auto const& b:blocks) total+=b.uncompressedSize;
  if (total>64ull*1024*1024 || !ReadBlocks(source,header,blocks,data,result)) return {};
  AuthoredStarTexture found;
  for (auto const& node:nodes) {
    if (node.offset>=data.size() || node.size>data.size()-node.offset) continue;
    auto file=SerializedFileParse::InspectSerializedFile(data.data()+node.offset,node.size);
    for (auto const& tex:file.textures) {
      if (tex.name!="star" || tex.textureFormat!=10 || tex.width!=128 || tex.height!=128) continue;
      if (!found.bytes.empty() || tex.imageCount!=1 || tex.mipCount<1 || tex.mipCount>8) return {};
      size_t bytes=0; int w=128;
      for(int mip=0;mip<tex.mipCount;++mip){bytes+=size_t((w+3)/4)*size_t((w+3)/4)*8;w=std::max(1,w/2);}
      if (tex.completeImageSize!=bytes) return {};
      uint64_t offset=0;
      if (tex.streamed) {
        if (tex.streamDataSize!=bytes) return {};
        auto slash=tex.streamDataPath.find_last_of('/');
        auto leaf=tex.streamDataPath.substr(slash==std::string::npos?0:slash+1);
        DirectoryNode const* stream=nullptr;
        for (auto const& candidate:nodes) if(candidate.path==leaf){if(stream)return {};stream=&candidate;}
        if (!stream || stream->offset>=data.size() || stream->size>data.size()-stream->offset ||
            tex.streamDataOffset>stream->size || bytes>stream->size-tex.streamDataOffset) return {};
        offset=stream->offset+tex.streamDataOffset;
      } else {
        if (tex.imageDataSize!=bytes || tex.imageDataFileOffset>node.size || bytes>node.size-tex.imageDataFileOffset) return {};
        offset=node.offset+tex.imageDataFileOffset;
      }
      if (offset>data.size() || bytes>data.size()-offset) return {};
      found.mipCount=tex.mipCount;
      found.bytes.assign(data.begin()+offset,data.begin()+offset+bytes);
    }
  }
  return found;
}


namespace {

bool IsAstcHdrTextureFormat(int32_t format) {
  // Unity 2021 TextureFormat values: ASTC_HDR_4x4 through ASTC_HDR_12x12.
  return format >= 66 && format <= 71;
}

bool IsHdrTextureFormat(int32_t format) {
  // Unity TextureFormat enum values. Floating-point formats, RGB9e5 and BC6H
  // can be normalized to RGBAHalf. ASTC HDR is preserved as compressed data.
  switch (format) {
    case 15: // RHalf
    case 16: // RGHalf
    case 17: // RGBAHalf
    case 18: // RFloat
    case 19: // RGFloat
    case 20: // RGBAFloat
    case 22: // RGB9e5
    case 24: // BC6H
      return true;
    default:
      return IsAstcHdrTextureFormat(format);
  }
}

uint16_t FloatToHalf(float value) {
  if (!std::isfinite(value)) value = 0.0f;
  value = std::clamp(value, -65504.0f, 65504.0f);
  uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  uint32_t const sign = (bits >> 16) & 0x8000u;
  int32_t exponent = static_cast<int32_t>((bits >> 23) & 0xffu) - 127 + 15;
  uint32_t mantissa = bits & 0x7fffffu;
  if (exponent <= 0) {
    if (exponent < -10) return static_cast<uint16_t>(sign);
    mantissa = (mantissa | 0x800000u) >> static_cast<unsigned>(1 - exponent);
    if ((mantissa & 0x1000u) != 0) mantissa += 0x2000u;
    return static_cast<uint16_t>(sign | (mantissa >> 13));
  }
  if (exponent >= 31) return static_cast<uint16_t>(sign | 0x7bffu);
  if ((mantissa & 0x1000u) != 0) {
    mantissa += 0x2000u;
    if ((mantissa & 0x800000u) != 0) {
      mantissa = 0;
      ++exponent;
      if (exponent >= 31) return static_cast<uint16_t>(sign | 0x7bffu);
    }
  }
  return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exponent) << 10) | (mantissa >> 13));
}

size_t TextureMipBytes(int32_t format, int width, int height) {
  if (width <= 0 || height <= 0) return 0;
  size_t const pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
  if (format == 24) return TextureDecode::CompressedSize(TextureDecode::Format::BC6H, width, height);
  if (IsAstcHdrTextureFormat(format)) {
    static constexpr int blockSizes[] = {4, 5, 6, 8, 10, 12};
    size_t const block = static_cast<size_t>(blockSizes[format - 66]);
    size_t const blocksX = (static_cast<size_t>(width) + block - 1) / block;
    size_t const blocksY = (static_cast<size_t>(height) + block - 1) / block;
    if (blocksY == 0 || blocksX > std::numeric_limits<size_t>::max() / blocksY / 16) return 0;
    return blocksX * blocksY * 16;
  }
  if (format == 22) return pixels * 4;
  size_t channels = 0, bytesPerChannel = 0;
  switch (format) {
    case 15: channels = 1; bytesPerChannel = 2; break;
    case 16: channels = 2; bytesPerChannel = 2; break;
    case 17: channels = 4; bytesPerChannel = 2; break;
    case 18: channels = 1; bytesPerChannel = 4; break;
    case 19: channels = 2; bytesPerChannel = 4; break;
    case 20: channels = 4; bytesPerChannel = 4; break;
    default: return 0;
  }
  if (pixels > std::numeric_limits<size_t>::max() / (channels * bytesPerChannel)) return 0;
  return pixels * channels * bytesPerChannel;
}

size_t TextureMipChainBytes(int32_t format, int width, int height, int mipCount) {
  if (width <= 0 || height <= 0 || mipCount <= 0 || mipCount > 16) return 0;
  size_t total = 0;
  for (int mip = 0; mip < mipCount; ++mip) {
    size_t const bytes = TextureMipBytes(format, width, height);
    if (bytes == 0 || total > std::numeric_limits<size_t>::max() - bytes) return 0;
    total += bytes;
    if (width == 1 && height == 1) break;
    width = std::max(1, width / 2);
    height = std::max(1, height / 2);
  }
  return total;
}

bool ResolveTexturePayload(std::vector<DirectoryNode> const& nodes, std::vector<uint8_t> const& data,
                           DirectoryNode const& owner, SerializedFileParse::TextureObject const& texture,
                           uint8_t const*& bytes, size_t& available) {
  bytes = nullptr;
  available = 0;
  if (texture.streamed) {
    auto slash = texture.streamDataPath.find_last_of('/');
    std::string const leaf = texture.streamDataPath.substr(slash == std::string::npos ? 0 : slash + 1);
    DirectoryNode const* stream = nullptr;
    for (auto const& candidate : nodes) {
      auto candidateSlash = candidate.path.find_last_of('/');
      std::string const candidateLeaf = candidate.path.substr(candidateSlash == std::string::npos ? 0 : candidateSlash + 1);
      if (candidate.path == texture.streamDataPath || candidateLeaf == leaf) {
        if (stream) return false;
        stream = &candidate;
      }
    }
    if (!stream || stream->offset > data.size() || stream->size > data.size() - stream->offset ||
        texture.streamDataOffset > stream->size) return false;
    uint64_t const left = stream->size - texture.streamDataOffset;
    if (texture.streamDataSize == 0 || texture.streamDataSize > left) return false;
    bytes = data.data() + stream->offset + texture.streamDataOffset;
    available = texture.streamDataSize;
    return true;
  }
  if (texture.imageDataSize == 0 || texture.imageDataFileOffset > owner.size ||
      texture.imageDataSize > owner.size - texture.imageDataFileOffset ||
      owner.offset > data.size() || owner.size > data.size() - owner.offset) return false;
  bytes = data.data() + owner.offset + texture.imageDataFileOffset;
  available = texture.imageDataSize;
  return true;
}

bool ConvertHdrTextureToRgbaHalf(int32_t format, int width, int height, int mipCount,
                                 uint8_t const* source, size_t sourceSize, std::vector<uint8_t>& output) {
  if (!source || width <= 0 || height <= 0 || width > 16384 || height > 16384 || mipCount <= 0 || mipCount > 16 ||
      size_t(width) * size_t(height) > 64ull * 1024ull * 1024ull) return false;
  size_t const expected = TextureMipChainBytes(format, width, height, mipCount);
  // A single replacement is capped to 48 MiB of RGBAHalf output. Larger
  // textures are left untouched rather than risking a Quest memory spike.
  size_t outputSize = 0;
  int w = width, h = height;
  for (int mip = 0; mip < mipCount; ++mip) {
    size_t pixels = size_t(w) * size_t(h);
    if (pixels > (48ull * 1024ull * 1024ull - outputSize) / 8ull) return false;
    outputSize += pixels * 8ull;
    if (w == 1 && h == 1) break;
    w = std::max(1, w / 2); h = std::max(1, h / 2);
  }
  if (expected == 0 || sourceSize < expected) return false;
  std::vector<uint8_t> result(outputSize);
  size_t srcOffset = 0, dstOffset = 0;
  w = width; h = height;
  constexpr uint16_t one = 0x3c00u;
  for (int mip = 0; mip < mipCount; ++mip) {
    size_t const pixels = size_t(w) * size_t(h);
    size_t const inBytes = TextureMipBytes(format, w, h);
    uint8_t* dst = result.data() + dstOffset;
    if (format == 17) {
      std::memcpy(dst, source + srcOffset, pixels * 8);
    } else if (format == 24) {
      std::vector<float> decoded;
      if (!TextureDecode::DecodeBc6hHdrMip(source + srcOffset, inBytes, w, h, decoded) || decoded.size() != pixels * 4) return false;
      for (size_t i = 0; i < pixels * 4; ++i) {
        uint16_t half = FloatToHalf(decoded[i]);
        std::memcpy(dst + i * 2, &half, 2);
      }
    } else if (format == 22) {
      // RGB9e5 stores three unsigned 9-bit mantissas with one shared 5-bit
      // exponent. Decode directly to linear float before packing to RGBAHalf.
      for (size_t i = 0; i < pixels; ++i) {
        uint32_t packed = 0;
        std::memcpy(&packed, source + srcOffset + i * 4, 4);
        int const exponent = static_cast<int>((packed >> 27) & 0x1fu) - 24;
        float const scale = std::ldexp(1.0f, exponent);
        uint16_t rgba[4] = {
            FloatToHalf(static_cast<float>(packed & 0x1ffu) * scale),
            FloatToHalf(static_cast<float>((packed >> 9) & 0x1ffu) * scale),
            FloatToHalf(static_cast<float>((packed >> 18) & 0x1ffu) * scale),
            0x3c00u};
        std::memcpy(dst + i * 8, rgba, 8);
      }
    } else {
      size_t channels = format == 15 || format == 18 ? 1 : format == 16 || format == 19 ? 2 : 4;
      size_t channelBytes = (format >= 18) ? 4 : 2;
      for (size_t i = 0; i < pixels; ++i) {
        uint16_t rgba[4] = {0, 0, 0, one};
        for (size_t c = 0; c < channels; ++c) {
          uint16_t value = 0;
          if (channelBytes == 2) {
            std::memcpy(&value, source + srcOffset + (i * channels + c) * 2, 2);
          } else {
            float f = 0.0f;
            std::memcpy(&f, source + srcOffset + (i * channels + c) * 4, 4);
            value = FloatToHalf(f);
          }
          rgba[c] = value;
        }
        std::memcpy(dst + i * 8, rgba, 8);
      }
    }
    srcOffset += inBytes;
    dstOffset += pixels * 8;
    if (w == 1 && h == 1) break;
    w = std::max(1, w / 2); h = std::max(1, h / 2);
  }
  output.swap(result);
  return true;
}

struct TextureInventoryEntry {
  SerializedFileParse::TextureObject texture;
  DirectoryNode const* owner = nullptr;
};

struct TextureInventory {
  // `parsed` means the supported Texture2D inventory is complete, not merely
  // that one serialized file happened to contain a readable texture. A
  // partial inventory must never be treated as a valid negative scan/cache.
  bool parsed = false;
  bool complete = true;
  int textureCount = 0;
  int serializedFileCount = 0;
  int incompleteSerializedFileCount = 0;
  std::map<std::string, std::vector<TextureInventoryEntry>> allByKey;
  std::map<std::string, std::vector<TextureInventoryEntry>> hdrByKey;
  std::vector<DirectoryNode> nodes;
  std::vector<uint8_t> data;
};

TextureInventory ReadTextureInventory(std::string const& bundlePath, bool retainPayload) {
  TextureInventory inventory;
  ArchiveHeader header;
  std::vector<StorageBlock> blocks;
  Result result;
  FileSource source;
  if (!source.Open(bundlePath, result) || !ParseArchive(source, header, blocks, inventory.nodes, result)) return inventory;
  // Keep the scanner bounded on Quest. The Android side only needs a compact
  // name/size/format index, so release its decompressed bytes before opening
  // the donor. The donor remains resident only while its HDR payloads are read.
  uint64_t uncompressedBytes = 0;
  for (auto const& block : blocks) {
    if (block.uncompressedSize > 384ull * 1024ull * 1024ull - uncompressedBytes) return inventory;
    uncompressedBytes += block.uncompressedSize;
  }
  if (!ReadBlocks(source, header, blocks, inventory.data, result)) return inventory;
  for (auto const& node : inventory.nodes) {
    if (node.offset > inventory.data.size() || node.size > inventory.data.size() - node.offset) {
      inventory.complete = false;
      ++inventory.incompleteSerializedFileCount;
      continue;
    }
    auto file = SerializedFileParse::InspectSerializedFile(inventory.data.data() + node.offset, node.size);
    if (!file.isSerializedFile) continue; // Stream/resource node, not a serialized asset file.
    ++inventory.serializedFileCount;
    if (!file.parsed || (!file.typeTreePresent && file.textureObjectCount > 0)) {
      // Type-tree-stripped Texture2D objects are visible in the class table but
      // their names, dimensions and formats cannot be inspected. Treating the
      // textures we did read elsewhere as the whole inventory could create a
      // false unique match or cache a false negative.
      inventory.complete = false;
      ++inventory.incompleteSerializedFileCount;
      continue;
    }
    if (!file.typeTreePresent) continue;
    if (file.textureObjectCount < 0 ||
        file.textures.size() != static_cast<size_t>(file.textureObjectCount)) {
      inventory.complete = false;
      ++inventory.incompleteSerializedFileCount;
      continue;
    }
    for (auto& texture : file.textures) {
      ++inventory.textureCount;
      // This inventory is populated from Texture2D class objects only.
      // Reject known non-2D dimensions and multi-image objects; older type
      // trees may omit m_TextureDimension, in which case the class ID remains
      // the type discriminator. Invalid identity metadata makes the inventory
      // incomplete rather than silently turning a potentially matching HDR
      // asset into a cached negative result.
      if (texture.name.empty() || texture.width <= 0 || texture.height <= 0 || texture.width > 16384 ||
          texture.height > 16384 || texture.mipCount <= 0 || texture.mipCount > 16 ||
          texture.imageCount != 1 || (texture.textureDimension != -1 && texture.textureDimension != 2) ||
          (texture.colorSpace < -1 || texture.colorSpace > 1)) {
        inventory.complete = false;
        ++inventory.incompleteSerializedFileCount;
        continue;
      }
      std::string const key = HdrTextureKey(texture.name, texture.width, texture.height, texture.mipCount);
      if (key.empty()) {
        inventory.complete = false;
        ++inventory.incompleteSerializedFileCount;
        continue;
      }
      TextureInventoryEntry entry{texture, retainPayload ? &node : nullptr};
      inventory.allByKey[key].push_back(entry);
      if (IsHdrTextureFormat(texture.textureFormat)) inventory.hdrByKey[key].push_back(std::move(entry));
    }
  }
  inventory.parsed = inventory.complete && inventory.textureCount > 0;
  if (!retainPayload) {
    inventory.nodes.clear();
    inventory.data.clear();
  }
  return inventory;
}

} // namespace

std::string HdrTextureKey(std::string_view name, int width, int height, int mipCount) {
  if (name.empty() || width <= 0 || height <= 0 || mipCount <= 0) return {};
  std::string key;
  key.reserve(name.size() + 32);
  for (unsigned char c : name) key.push_back(static_cast<char>(std::tolower(c)));
  key += "|" + std::to_string(width) + "x" + std::to_string(height) + "|m" + std::to_string(mipCount);
  return key;
}

HdrTextureRecoveryScan ScanHdrTextureRecovery(std::string const& androidBundlePath,
                                               std::string const& donorBundlePath) {
  return ScanHdrTextureRecovery(androidBundlePath, std::vector<std::string>{donorBundlePath});
}

HdrTextureRecoveryScan ScanHdrTextureRecovery(std::string const& androidBundlePath,
                                               std::vector<std::string> const& donorBundlePaths) {
  HdrTextureRecoveryScan result;
  if (androidBundlePath.empty() || donorBundlePaths.empty()) {
    result.message = "Android bundle or HDR donor path is unavailable";
    return result;
  }
  if (std::find(donorBundlePaths.begin(), donorBundlePaths.end(), androidBundlePath) != donorBundlePaths.end() &&
      donorBundlePaths.size() == 1) {
    result.message = "Android bundle cannot be used as its own HDR donor";
    return result;
  }

  // Parse and retain the compact Android metadata inventory once, not once per
  // Windows build. The donor's decompressed bytes are released at the end of
  // each iteration, keeping peak memory bounded by Android + one donor.
  auto android = ReadTextureInventory(androidBundlePath, false);
  result.androidParsed = android.parsed;
  result.androidTextureCount = android.textureCount;
  if (!android.parsed) {
    result.message = android.incompleteSerializedFileCount > 0
        ? "Android Texture2D inventory is incomplete; refusing ambiguous or negative recovery"
        : "Android bundle contains no complete Texture2D inventory";
    return result;
  }
  constexpr size_t kMaximumRecoveredBytes = 64ull * 1024ull * 1024ull;
  size_t recoveredBytes = 0;
  std::set<std::string> recoveredKeys;
  size_t donorCandidatesRead = 0;
  for (auto const& donorBundlePath : donorBundlePaths) {
    if (donorBundlePath.empty() || donorBundlePath == androidBundlePath) continue;
    auto donor = ReadTextureInventory(donorBundlePath, true);
    if (!donor.parsed) continue;
    result.donorParsed = true;
    ++donorCandidatesRead;
    result.donorTextureCount += donor.textureCount;

    for (auto const& [key, entries] : donor.hdrByKey) {
      result.donorHdrTextureCount += static_cast<int>(entries.size());
      if (entries.size() != 1) {
        result.ambiguousTextureCount += static_cast<int>(entries.size());
        continue;
      }
      auto target = android.allByKey.find(key);
      if (target == android.allByKey.end()) continue;
      if (target->second.size() != 1) { ++result.ambiguousTextureCount; continue; }
      auto const& sourceTexture = entries.front().texture;
      auto const& targetTexture = target->second.front().texture;
      if (IsHdrTextureFormat(targetTexture.textureFormat)) continue;
      // A preferred Windows build wins if multiple donor bundles contain the
      // same matching texture. Later builds only fill keys not found earlier.
      if (recoveredKeys.contains(key)) continue;

      uint8_t const* payload = nullptr;
      size_t payloadSize = 0;
      if (!entries.front().owner ||
          !ResolveTexturePayload(donor.nodes, donor.data, *entries.front().owner, sourceTexture, payload, payloadSize)) continue;
      HdrTextureRecovery recovery;
      recovery.name = sourceTexture.name;
      recovery.width = sourceTexture.width;
      recovery.height = sourceTexture.height;
      recovery.mipCount = std::max(1, sourceTexture.mipCount);
      recovery.sourceFormat = sourceTexture.textureFormat;
      recovery.sourceColorSpace = sourceTexture.colorSpace;
      if (IsAstcHdrTextureFormat(recovery.sourceFormat)) {
        size_t const expected = TextureMipChainBytes(recovery.sourceFormat, recovery.width,
                                                     recovery.height, recovery.mipCount);
        // Unity's ASTC HDR formats are 16-byte blocks. Keep the original chain
        // intact and let the runtime upload it only when the device supports the
        // exact authored ASTC HDR format.
        if (expected == 0 || expected > 48ull * 1024ull * 1024ull || payloadSize < expected) continue;
        recovery.compressedData.assign(payload, payload + expected);
      } else if (!ConvertHdrTextureToRgbaHalf(recovery.sourceFormat, recovery.width, recovery.height,
                                              recovery.mipCount, payload, payloadSize, recovery.rgbaHalf)) {
        continue;
      }
      size_t const recoveryBytes = recovery.compressedData.empty() ? recovery.rgbaHalf.size() : recovery.compressedData.size();
      if (recoveryBytes == 0 || recoveryBytes > kMaximumRecoveredBytes - recoveredBytes) continue;
      recoveredBytes += recoveryBytes;
      recoveredKeys.insert(key);
      result.recoveries.push_back(std::move(recovery));
      ++result.missingHdrTextureCount;
    }
  }
  result.message = "Android textures=" + std::to_string(result.androidTextureCount) +
      ", donor bundles=" + std::to_string(donorCandidatesRead) +
      ", donor textures=" + std::to_string(result.donorTextureCount) +
      ", donor HDR=" + std::to_string(result.donorHdrTextureCount) +
      ", recoverable=" + std::to_string(result.missingHdrTextureCount) +
      ", ambiguous=" + std::to_string(result.ambiguousTextureCount);
  return result;
}

static ShaderScan ScanShadersUncached(std::string const& bundlePath) {
  ShaderScan scan;
  ArchiveHeader header;
  std::vector<DirectoryNode> nodes;
  std::vector<uint8_t> data;
  Result result;

  FileSource source;
  if (!source.Open(bundlePath, result)) {
    scan.message = result.message.empty() ? "bundle unreadable" : result.message;
    return scan;
  }
  std::vector<StorageBlock> blocks;
  if (!ParseArchive(source, header, blocks, nodes, result) ||
      !ReadBlocks(source, header, blocks, data, result)) {
    scan.message = result.message.empty() ? "bundle could not be unpacked" : result.message;
    return scan;
  }

  std::set<int32_t> platforms;
  std::set<int32_t> programTypes;
  int shadersWithStageInfo = 0;
  for (auto const& node : nodes) {
    if (node.offset >= data.size()) continue;
    size_t const available = static_cast<size_t>(
        std::min<uint64_t>(node.size, data.size() - node.offset));
    auto file = SerializedFileParse::InspectSerializedFile(data.data() + node.offset, available);
    if (!file.isSerializedFile) continue;  // raw .resS payload node, not an error
    scan.serializedFiles++;
    scan.hasAuthoredCameraOrProbe |= file.hasAuthoredCameraOrProbe;
    if (scan.unityVersion.empty()) scan.unityVersion = file.unityVersion;
    if (!file.typeTreePresent) scan.typeTreeStripped = true;
    scan.shaderObjects += file.shaderObjectCount;
    for (auto const& shader : file.shaders) {
      bool needsSeparateEye = false;
      bool needsTessellation = false;
      if (shader.parsedFormRead) {
        ++shadersWithStageInfo;
        needsSeparateEye = std::any_of(shader.programRefs.begin(), shader.programRefs.end(), [](auto const& ref) {
              return ref.stage == SerializedFileParse::kProgramStageGeometry ||
                     ref.stage == SerializedFileParse::kProgramStageHull || ref.stage == SerializedFileParse::kProgramStageDomain;
            });
        needsTessellation = std::any_of(shader.programRefs.begin(), shader.programRefs.end(), [](auto const& ref) {
          return ref.stage == SerializedFileParse::kProgramStageHull || ref.stage == SerializedFileParse::kProgramStageDomain;
        });
      }
      if (!shader.name.empty()) scan.shaderNames.push_back(shader.name);
      bool runsHere = false;
      for (int32_t platform : shader.platforms) {
        platforms.insert(platform);
        if (SerializedFileParse::ShaderPlatformRunsOnQuest(platform)) runsHere = true;
      }
      if (runsHere) {
        scan.shadersRunnableOnQuest++;
        if (WireframePolicy::DonorShader(shader.name))
          scan.wireframeDonorAssetPaths.push_back(std::string(kRenderDependencyAssetPrefix)+std::to_string(shader.pathID));
      }

      // Decompress and split the shader's program store. This is what turns
      // "the platform field says Direct3D" into "here are the N programs, and
      // here is what each one is" -- the difference between knowing conversion
      // is needed and being able to do it.
      auto decoded = SerializedFileParse::DecodeShaderPrograms(
          data.data() + node.offset, available, shader);
      if (!decoded.ok) scan.undecodableShaders++;
      if (decoded.ok && !shader.name.empty()) {
        auto& precisionProfile = scan.precisionProfilesByShader[shader.name];
        for (auto const& program : decoded.programs) {
          if (program.raw || !SerializedFileParse::GpuProgramIsGlslSource(program.programType) || program.code.empty()) continue;
          std::string_view const source(reinterpret_cast<char const*>(program.code.data()), program.code.size());
          ShaderPrecisionPolicy::Merge(precisionProfile, ShaderPrecisionPolicy::AnalyzeGlsl(source));
        }
      }
      if(decoded.ok && shader.name=="FX/CensorWorldSpace") {
        constexpr std::string_view binding="_GrabTexture";
        auto exact=[&](auto const& bytes){
          for(auto it=bytes.begin();it!=bytes.end();) {
            auto at=std::search(it,bytes.end(),binding.begin(),binding.end());if(at==bytes.end())break;
            auto after=at+binding.size();
            if(after==bytes.end()||(!std::isalnum(static_cast<unsigned char>(*after))&&*after!='_'))return true;
            it=after;
          }return false;
        };
        for(auto const& program:decoded.programs)if(exact(program.code)||exact(program.rawBytes))scan.hasCensorScreenProjection=true;
      }
      StereoBindings::Mask bindings = 0;
      CameraTextureUsageR138::Mask cameraTextures=0;
      if (!decoded.ok || !shader.parsedFormRead || shader.platforms.size() != 1 || shader.programRefs.empty()) {
        bindings = StereoBindings::All;
        cameraTextures=CameraTextureUsageR138::All;
      } else {
        std::map<uint32_t, StereoBindings::Mask> referenced;
        for (auto const& ref : shader.programRefs) {
          // Original DX11 entries remain in the archive, but the GLES player
          // cannot select them. Include every runnable GLES variant instead.
          if (!SerializedFileParse::GpuProgramIsGlslSource(ref.gpuProgramType)) continue;
          auto& required = referenced[ref.blobIndex];
          auto parameters = ref.parameters;
          bool parametersRead = !parameters.empty();
          if (ref.hasParameterBlob) {
            SerializedFileParse::ShaderSubProgram const* parameterBlob = nullptr;
            bool unique = true;
            for (auto const& program : decoded.programs) if (program.blobIndex == static_cast<int32_t>(ref.parameterBlobIndex)) {
              if (parameterBlob) unique = false;
              parameterBlob = &program;
            }
            SerializedFileParse::ProgramParameters fromBlob;
            parametersRead = unique && parameterBlob && parameterBlob->raw &&
                SerializedFileParse::ParseParameterBlob(shader.parameterSchema, parameterBlob->rawBytes.data(),
                                                       parameterBlob->rawBytes.size(), fromBlob);
            if (parametersRead) {
              if (auto names = shader.passNames.find({ref.subShader, ref.pass}); names != shader.passNames.end())
                fromBlob.ResolveNames(names->second);
              fromBlob.Merge(parameters);
              parameters = std::move(fromBlob);
            }
          }
          if (!parametersRead) { required = StereoBindings::All; cameraTextures=CameraTextureUsageR138::All; }
          auto collect = [&](auto const& parameters) {
            for (auto const& parameter : parameters) {
              if (parameter.name.empty()) { required = StereoBindings::All; cameraTextures=CameraTextureUsageR138::All; continue; }
              cameraTextures |= CameraTextureUsageR138::Named(parameter.name);
              std::string_view name = parameter.name;
              if (name.starts_with(StereoBindings::MatrixPrefix)) name.remove_prefix(StereoBindings::MatrixPrefix.size());
              for (unsigned i = 0; i < StereoBindings::Names.size(); ++i)
                if (name == StereoBindings::Names[i]) required |= StereoBindings::Mask(1) << i;
            }
          };
          collect(parameters.vectors); collect(parameters.matrices); collect(parameters.textures);
          for (auto const& buffer : parameters.constantBuffers) { collect(buffer.vectors); collect(buffer.matrices); }
        }
        if (referenced.empty()) {bindings = StereoBindings::All;cameraTextures=CameraTextureUsageR138::All;}
        for (auto [blob, required] : referenced) {
          SerializedFileParse::ShaderSubProgram const* found = nullptr;
          for (auto const& program : decoded.programs) if (!program.raw && program.blobIndex == static_cast<int32_t>(blob)) {
            if (found) { bindings = StereoBindings::All; cameraTextures=CameraTextureUsageR138::All; break; }
            found = &program;
          }
          if (!found || found->code.empty() || !SerializedFileParse::GpuProgramIsGlslSource(found->programType)) { bindings = StereoBindings::All; cameraTextures=CameraTextureUsageR138::All; break; }
          auto text=std::string_view(reinterpret_cast<char const*>(found->code.data()), found->code.size());
          bindings |= StereoBindings::UsedByProgram(text, required);
          cameraTextures |= CameraTextureUsageR138::UsedByProgram(text);
        }
      }
      if (!shader.name.empty()) {scan.stereoBindingMasks[shader.name] |= bindings;scan.cameraTextureMasks[shader.name] |= cameraTextures;}
      size_t realPrograms = 0;
      for (auto const& program : decoded.programs) {
        if (!program.raw) realPrograms++;
        if (!program.raw && (program.programType == SerializedFileParse::kGpuProgramDX11HullSM50 ||
                             program.programType == SerializedFileParse::kGpuProgramDX11DomainSM50)) needsTessellation = true;
        // Check the store as well as pass references. An unused/legacy geometry
        // entry may survive even when pass metadata was incomplete or removed.
        if (!program.raw && (program.programType == SerializedFileParse::kGpuProgramDX11GeometrySM40 ||
            program.programType == SerializedFileParse::kGpuProgramDX11GeometrySM50 ||
            program.programType == SerializedFileParse::kGpuProgramDX11HullSM50 ||
            program.programType == SerializedFileParse::kGpuProgramDX11DomainSM50)) needsSeparateEye = true;
      }
      bool grassBaked = decoded.ok && shader.parsedFormRead && !shader.name.empty();
      bool sawGrass = false;
      for(auto const& ref:shader.programRefs){
        if(ref.stage>=2&&ref.stage<=4)grassBaked=false;
        if(ref.stage!=0||!SerializedFileParse::GpuProgramIsGlslSource(ref.gpuProgramType))continue;
        sawGrass=true;bool marker=false;for(auto const& program:decoded.programs)if(!program.raw&&program.blobIndex==static_cast<int32_t>(ref.blobIndex)&&SerializedFileParse::GpuProgramIsGlslSource(program.programType)){
          std::string_view code(reinterpret_cast<char const*>(program.code.data()),program.code.size());marker=code.find(Vivify::GrassLowering::Marker)!=std::string_view::npos;break;
        }grassBaked &= marker;
      }
      if(grassBaked&&sawGrass){scan.grassBakedShaderNames.push_back(shader.name);needsSeparateEye=false;needsTessellation=false;}
      // Unity's GLES combined programs can have only a vertex ref even when
      // the pass also contains geometry. Inspect the parsed stage mask, too.
      bool nativeGeometryMask=false, nativeTessellationMask=false;
      if(shader.parsedFormRead) for(auto const& [_,at]:shader.programMaskOffsets)if(at<=available && available-at>=4){
        auto const mask=ReadU32(data.data()+node.offset+at,false);
        nativeGeometryMask |= bool(mask & 8u); nativeTessellationMask |= bool(mask & (16u|32u));
      }
      bool nativeGeometryCode=false;
      if(decoded.ok && nativeGeometryMask)for(auto const& p:decoded.programs)if(!p.raw&&SerializedFileParse::GpuProgramIsGlslSource(p.programType)){
        std::string_view code(reinterpret_cast<char const*>(p.code.data()),p.code.size());
        nativeGeometryCode |= code.find("#ifdef GEOMETRY")!=std::string_view::npos || code.find("#if defined(GEOMETRY)")!=std::string_view::npos;
      }
      needsTessellation |= nativeTessellationMask;
      bool const geometryStage = shader.parsedFormRead && (nativeGeometryCode || std::any_of(shader.programRefs.begin(),shader.programRefs.end(),[](auto const& ref){return ref.stage==SerializedFileParse::kProgramStageGeometry;}));
      if (needsSeparateEye || geometryStage || nativeTessellationMask) scan.separateEyeShaderNames.push_back(shader.name);
      if (geometryStage && !needsTessellation && !shader.name.empty()) {
        scan.geometryShaderNames.insert(shader.name);
        if(runsHere)scan.geometryDonorAssets.emplace(shader.name,std::string(kRenderDependencyAssetPrefix)+std::to_string(shader.pathID));
      }
      if (needsTessellation) scan.tessellationShaderNames.push_back(shader.name.empty() ? "shader@" + std::to_string(shader.pathID) : shader.name);
      if (decoded.ok && realPrograms == 0 && !shader.name.empty()) scan.emptyShaderNames.push_back(shader.name);
      for (auto const& grab : shader.grabTextures) {
        if (!grab.empty() && std::find(scan.grabTextureNames.begin(), scan.grabTextureNames.end(), grab) == scan.grabTextureNames.end())
          scan.grabTextureNames.push_back(grab);
        if(NativeGrabFix::Candidate(shader.name,grab)) {
          scan.nativeResolvedGrabCandidate=true;
          if(decoded.ok && shader.parsedFormRead && realPrograms>0)scan.resolvedGrabShaderNames.insert(shader.name);
        }
        if(runsHere && decoded.ok && shader.parsedFormRead && realPrograms>0 && NativeGrabFix::DonorCandidate(shader.name,grab))
          scan.resolvedGrabDonorAssets.emplace(shader.name,std::string(kRenderDependencyAssetPrefix)+std::to_string(shader.pathID));
        if(decoded.ok && shader.parsedFormRead && Vivify::CompatibilityR132::GlassCapture(shader.name,grab))scan.hasAuthoredGlassCapture=true;
      }
      bool depthHere = false;
      for (auto const& program : decoded.programs) {
        static constexpr std::string_view kDepth = "CameraDepthTexture";  // and _LastCameraDepthTexture
        auto names = [](std::vector<uint8_t> const& bytes) {
          return !bytes.empty() && std::string_view(reinterpret_cast<char const*>(bytes.data()), bytes.size()).find(kDepth) != std::string_view::npos;
        };
        if (!depthHere && (names(program.code) || names(program.rawBytes) || names(program.trailing))) {
          depthHere = true;
        }
      }
      if (depthHere) {
        scan.samplesCameraDepth = true;
        scan.cameraDepthShaderNames.push_back(shader.name.empty() ? std::string("?") : shader.name);
      }
      int glslHere = 0;
      bool multiviewHere = false;
      for (auto const& program : decoded.programs) {
        if (program.raw || !SerializedFileParse::GpuProgramIsGlslSource(program.programType)) continue;
        static constexpr std::string_view kMultiview = "GL_OVR_multiview";
        glslHere++;
        if (!program.code.empty() && std::string_view(reinterpret_cast<char const*>(program.code.data()), program.code.size()).find(kMultiview) != std::string_view::npos) {
          multiviewHere = true;
        }
      }
      if (decoded.ok && shader.parsedFormRead && shader.platforms.size() == 1 && !shader.name.empty() && !needsSeparateEye) {
        std::map<uint32_t, SerializedFileParse::ShaderSubProgram const*> programsById;
        for (auto const& program : decoded.programs) if (!program.raw) programsById[program.blobIndex] = &program;
        bool seen[2]{}, valid[2]{true,true};
        for (auto const& ref : shader.programRefs) {
          auto found = programsById.find(ref.blobIndex);
          auto* program = found == programsById.end() ? nullptr : found->second;
          bool mesh = false, particle = false;
          auto keyword = [&](std::string const& k) { mesh |= k == "INSTANCING_ON"; particle |= k == "PROCEDURAL_INSTANCING_ON"; };
          for (auto k : ref.keywordIndices) if (k < shader.keywordNames.size()) keyword(shader.keywordNames[k]);
          if (shader.keywordNames.empty() && program) {
            for (auto const& k : program->keywords) keyword(k);
            for (auto const& k : program->localKeywords) keyword(k);
          }
          if ((!mesh && !particle) || ref.stage != SerializedFileParse::kProgramStageVertex) continue;
          int const mode = particle ? 1 : 0;
          // Unity chooses only GLES references on Android. A skipped DX11
          // reference may alias a converted blob in the 2019 store, whose
          // header now describes the GLES variant rather than the old PC
          // variant. Do not infer the old reference's keywords from that blob.
          // Conversion marks incomplete selected-variant coverage separately.
          if (!SerializedFileParse::GpuProgramIsGlslSource(ref.gpuProgramType)) continue;
          if (!program || !SerializedFileParse::GpuProgramIsGlslSource(program->programType)) {
            valid[mode] = false;
            continue;
          }
          seen[mode] = true;
          std::string_view code(reinterpret_cast<char const*>(program->code.data()), program->code.size());
          // A GLSL token was not enough: R76 enabled incomplete bindings.
          // Ordinary draws need the named instance ABI, no flat fallback,
          // and actual instance addressing. Procedural particles are a
          // different SSBO ABI and remain disabled until that is verified.
          if (mode) {
            valid[1] &= code.find(ParticleContractR128::Marker)!=std::string_view::npos &&
                code.find(ParticleContractR128::Block)!=std::string_view::npos &&
                code.find("vivify:incomplete-particle-coverage")==std::string_view::npos &&
                code.find("gl_InstanceID")!=std::string_view::npos;
            continue;
          }
          valid[mode] &= code.find("gl_InstanceID") != std::string_view::npos &&
              code.find("vivify:named-instancing-layout") != std::string_view::npos &&
              code.find("vivify:unverified-flat-instancing-layout") == std::string_view::npos &&
              code.find("vivify:incomplete-instancing-coverage") == std::string_view::npos &&
              code.find("UNITY_RUNTIME_INSTANCING_ARRAY_SIZE") != std::string_view::npos &&
              code.find("vivify:r126-native-instance-contract") != std::string_view::npos;
        }
        if (seen[0] && valid[0]) scan.meshInstancingShaderNames.insert(shader.name);
        if (seen[1] && valid[1]) scan.particleInstancingShaderNames.insert(shader.name);
        
      }
      if (decoded.ok && glslHere > 0 && !multiviewHere && !shader.name.empty()) {
        scan.singleViewOnlyShaderNames.push_back(shader.name);
      }
      // A geometry stage the conversion moved into the vertex stage (0.15.55):
      // its renderers need their meshes prepared per triangle.
      if (decoded.ok && !shader.name.empty()) {
        bool nativeReplay=false;
        for(auto const& p:decoded.programs)if(!p.raw&&p.platform==SerializedFileParse::kShaderPlatformGLES3Plus&&std::string_view(reinterpret_cast<char const*>(p.code.data()),p.code.size()).find(NativeGeometry::Marker)!=std::string_view::npos)nativeReplay=true;
        if(nativeReplay)scan.nativeTriangleShaderNames.push_back(shader.name);
        static constexpr std::string_view kLowered = "vivify:lowered-triangle-geometry";
        static constexpr std::string_view kV4 = "// vivify:lowered-geometry-v4 ";
        bool v3 = false;
        for (auto const& program : decoded.programs) {
          if (program.raw || !SerializedFileParse::GpuProgramIsGlslSource(program.programType)) continue;
          std::string_view text(reinterpret_cast<char const*>(program.code.data()),program.code.size());
          v3 |= text.find(kLowered) != std::string_view::npos;
          size_t at = text.find(kV4);
          if (at != std::string_view::npos) {
            size_t end = text.find_first_of("\r\n",at);
            auto signature=std::string(text.substr(at+kV4.size(),end==std::string_view::npos?end:end-at-kV4.size()));
            auto [it,added]=scan.loweredGeometryV4Layouts.emplace(shader.name,signature);
            if(!added && it->second!=signature) it->second.clear();
          }
        }
        if(v3) scan.loweredGeometryShaderNames.push_back(shader.name);
      }
      // Uniforms the GLSL declares as int (0.15.9): a material stores such a
      // property as a float, and the mod sets it as an integer too.
      if (decoded.ok && !shader.name.empty()) {
        for (auto const& program : decoded.programs) {
          if (program.raw || !SerializedFileParse::GpuProgramIsGlslSource(program.programType)) continue;
          std::string_view const text(reinterpret_cast<char const*>(program.code.data()), program.code.size());
          size_t at = 0;
          while ((at = text.find("uniform", at)) != std::string_view::npos) {
            size_t const lineEnd = std::min(text.find(';', at), text.find('\n', at));
            if (lineEnd == std::string_view::npos) break;
            std::string_view line = text.substr(at + 7, lineEnd - at - 7);
            at = lineEnd;
            auto trim = [](std::string_view v) {
              while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.remove_prefix(1);
              while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.remove_suffix(1);
              return v;
            };
            line = trim(line);
            for (std::string_view precision : {"highp ", "mediump ", "lowp "}) {
              if (line.rfind(precision, 0) == 0) line = trim(line.substr(precision.size()));
            }
            if (line.rfind("int ", 0) != 0 && line.rfind("int\t", 0) != 0) continue;
            std::string_view const name = trim(line.substr(4));
            if (!name.empty() && name.rfind("unity_", 0) != 0 && name.find_first_of(" [\t") == std::string_view::npos) {
              scan.intUniformNames[shader.name].emplace(name);
            }
          }
        }
      }
      // Every texture any of the shader's GLSL programs samples (0.15.10):
      // compared between a converted map's two-eye build and its single-view
      // build, it shows a shader whose two-eye code leaves a texture out.
      if (decoded.ok && !shader.name.empty()) {
        for (auto const& program : decoded.programs) {
          if (program.raw || !SerializedFileParse::GpuProgramIsGlslSource(program.programType)) continue;
          std::string_view const text(reinterpret_cast<char const*>(program.code.data()), program.code.size());
          size_t at = 0;
          while ((at = text.find("sampler", at)) != std::string_view::npos) {
            size_t const lineStart = text.rfind('\n', at) == std::string_view::npos ? 0 : text.rfind('\n', at) + 1;
            size_t const lineEnd = std::min(text.find(';', at), text.find('\n', at));
            at += 7;
            if (lineEnd == std::string_view::npos || text.substr(lineStart, at - lineStart).find("uniform") ==
                                                         std::string_view::npos) {
              continue;
            }
            size_t nameEnd = lineEnd;
            while (nameEnd > at && (text[nameEnd - 1] == ' ' || text[nameEnd - 1] == ']')) nameEnd--;
            size_t nameStart = nameEnd;
            while (nameStart > at && (std::isalnum(static_cast<unsigned char>(text[nameStart - 1])) ||
                                      text[nameStart - 1] == '_')) {
              nameStart--;
            }
            if (nameEnd > nameStart) {
              scan.samplerNamesByShader[shader.name].emplace(text.substr(nameStart, nameEnd - nameStart));
            }
          }
        }
      }
      // Textures the one-eye programs sample and no two-eye program does: the
      // shader's stereo variant leaves part of its effect out.
      if (decoded.ok && glslHere > 0 && multiviewHere && !shader.name.empty()) {
        std::set<std::string> mono, stereo;
        for (auto const& program : decoded.programs) {
          if (program.raw || !SerializedFileParse::GpuProgramIsGlslSource(program.programType)) continue;
          std::string_view const text(reinterpret_cast<char const*>(program.code.data()), program.code.size());
          bool const twoEye = text.find("GL_OVR_multiview") != std::string_view::npos;
          size_t at = 0;
          while ((at = text.find("sampler", at)) != std::string_view::npos) {
            size_t const lineStart = text.rfind('\n', at) == std::string_view::npos ? 0 : text.rfind('\n', at) + 1;
            size_t const lineEnd = std::min(text.find(';', at), text.find('\n', at));
            at += 7;
            if (lineEnd == std::string_view::npos || text.substr(lineStart, at - lineStart).find("uniform") ==
                                                         std::string_view::npos) {
              continue;
            }
            size_t nameEnd = lineEnd;
            while (nameEnd > at && (text[nameEnd - 1] == ' ' || text[nameEnd - 1] == ']')) nameEnd--;
            size_t nameStart = nameEnd;
            while (nameStart > at && (std::isalnum(static_cast<unsigned char>(text[nameStart - 1])) ||
                                      text[nameStart - 1] == '_')) {
              nameStart--;
            }
            if (nameEnd > nameStart) (twoEye ? stereo : mono).emplace(text.substr(nameStart, nameEnd - nameStart));
          }
        }
        for (auto const& name : mono) {
          if (!stereo.contains(name)) {
            scan.stereoDropsTextureShaderNames.push_back(shader.name);
            break;
          }
        }
      }
      for (auto const& program : decoded.programs) {
        scan.programs++;
        programTypes.insert(program.programType);
        if (SerializedFileParse::GpuProgramIsGlslSource(program.programType)) {
          scan.glslSourcePrograms++;
        } else {
          scan.binaryPrograms++;
        }
      }
    }
    if (scan.message.empty() && !file.message.empty()) scan.message = file.message;
  }

  scan.parsed = scan.serializedFiles > 0;
  scan.sceneStageInfoComplete = scan.parsed && !scan.typeTreeStripped && scan.shaderObjects > 0 &&
                                shadersWithStageInfo == scan.shaderObjects && scan.undecodableShaders == 0;
  scan.platforms.assign(platforms.begin(), platforms.end());
  std::sort(scan.tessellationShaderNames.begin(), scan.tessellationShaderNames.end());
  scan.tessellationShaderNames.erase(std::unique(scan.tessellationShaderNames.begin(), scan.tessellationShaderNames.end()), scan.tessellationShaderNames.end());
  scan.programTypes.assign(programTypes.begin(), programTypes.end());
  if (!scan.parsed && scan.message.empty()) {
    scan.message = "no SerializedFile found inside the archive";
  }
  for (auto it=scan.meshInstancingShaderNames.begin();it!=scan.meshInstancingShaderNames.end();) {
    if (std::count(scan.shaderNames.begin(),scan.shaderNames.end(),*it)!=1) it=scan.meshInstancingShaderNames.erase(it); else ++it;
  }
  for (auto it=scan.particleInstancingShaderNames.begin();it!=scan.particleInstancingShaderNames.end();) {
    if (std::count(scan.shaderNames.begin(),scan.shaderNames.end(),*it)!=1) it=scan.particleInstancingShaderNames.erase(it); else ++it;
  }
  return scan;
}

std::vector<ShaderPrecisionPolicy::Mismatch> FindShaderPrecisionMismatches(
    ShaderScan const& androidScan, ShaderScan const& translatedDonorScan) {
  if (!androidScan.parsed || !translatedDonorScan.parsed ||
      androidScan.typeTreeStripped || translatedDonorScan.typeTreeStripped) return {};
  // Duplicate shader names are ambiguous as an asset-level identity. Do not
  // authorize whole-bundle fallback from a name that points at multiple objects.
  std::map<std::string, size_t> androidCounts, donorCounts;
  for (auto const& name : androidScan.shaderNames) ++androidCounts[name];
  for (auto const& name : translatedDonorScan.shaderNames) ++donorCounts[name];
  std::map<std::string, ShaderPrecisionPolicy::Profile> native, donor;
  for (auto const& [name, profile] : androidScan.precisionProfilesByShader)
    if (androidCounts[name] == 1 && ShaderPrecisionPolicy::HasPotentialRegression(profile)) native.emplace(name, profile);
  for (auto const& [name, profile] : translatedDonorScan.precisionProfilesByShader)
    if (donorCounts[name] == 1) donor.emplace(name, profile);
  return ShaderPrecisionPolicy::Compare(native, donor);
}

ShaderScan ScanShaders(std::string const& bundlePath) {
  struct Entry {std::string file;uint64_t offset,size;std::filesystem::file_time_type stamp;ShaderScan scan;};
  static std::mutex mutex;static std::vector<Entry> cache;
  auto view=PackedCache::Get(Utf8Path(bundlePath));if(!view)return ScanShadersUncached(bundlePath);
  std::error_code ec;auto stamp=std::filesystem::last_write_time(view->path,ec);if(ec)return ScanShadersUncached(bundlePath);
  auto matches=[&](Entry const& e){return e.file==view->path&&e.offset==view->offset&&e.size==view->size&&e.stamp==stamp;};
  {std::lock_guard lock(mutex);auto it=std::find_if(cache.begin(),cache.end(),matches);if(it!=cache.end())return it->scan;}
  auto scan=ScanShadersUncached(bundlePath);
  auto after=PackedCache::Get(Utf8Path(bundlePath));auto afterStamp=std::filesystem::last_write_time(view->path,ec);
  if(scan.parsed && !scan.undecodableShaders && after && after->path==view->path && after->offset==view->offset && after->size==view->size && !ec && stamp==afterStamp){
    std::lock_guard lock(mutex);if(cache.size()>=24)cache.erase(cache.begin());cache.push_back({view->path,view->offset,view->size,stamp,scan});
  }
  return scan;
}

std::string DescribeShaderScan(ShaderScan const& scan) {
  if (!scan.parsed) return "shader scan failed: " + scan.message;
  std::string text = "unity=" + (scan.unityVersion.empty() ? std::string("?") : scan.unityVersion) +
                     " serializedFiles=" + std::to_string(scan.serializedFiles) +
                     " shaders=" + std::to_string(scan.shaderObjects) +
                     " runnableOnQuest=" + std::to_string(scan.shadersRunnableOnQuest) +
                     " platforms=[";
  for (size_t i = 0; i < scan.platforms.size(); i++) {
    if (i != 0) text += ", ";
    text += std::string(SerializedFileParse::ShaderPlatformName(scan.platforms[i])) + "(" +
            std::to_string(scan.platforms[i]) + ")";
  }
  text += "]";
  text += " programs=" + std::to_string(scan.programs) +
          " glslSource=" + std::to_string(scan.glslSourcePrograms) +
          " binary=" + std::to_string(scan.binaryPrograms) +
          " shadersWithTessellation=" + std::to_string(scan.tessellationShaderNames.size());
  if (!scan.programTypes.empty()) {
    text += " programTypes=[";
    for (size_t i = 0; i < scan.programTypes.size(); i++) {
      if (i != 0) text += ", ";
      text += std::string(SerializedFileParse::GpuProgramTypeName(scan.programTypes[i]));
    }
    text += "]";
  }
  if (scan.undecodableShaders > 0) {
    text += " undecodableShaders=" + std::to_string(scan.undecodableShaders);
  }
  if (scan.typeTreeStripped) text += " typeTree=stripped";
  if (!scan.message.empty()) text += " note='" + scan.message + "'";
  return text;
}

Result RepackBundle(std::string const& sourcePath, std::string const& destPath) {
  Result result;
  ArchiveHeader header;
  std::vector<DirectoryNode> nodes;
  std::vector<uint8_t> data;
  std::vector<TargetPlatformField> fields;
  if (!LoadAndScan(sourcePath, header, nodes, data, fields, result)) return result;

  int rebuilt = 0;
  for (size_t i = 0; i < nodes.size(); i++) {
    if (nodes[i].offset > data.size() || nodes[i].size > data.size() - nodes[i].offset) {
      result.status = Status::Corrupt;
      result.message = "directory node '" + nodes[i].path + "' points outside the unpacked data";
      return result;
    }
    size_t const available = static_cast<size_t>(nodes[i].size);
    auto rewritten = SerializedFileParse::RewriteSerializedFile(
        data.data() + nodes[i].offset, available, {});
    // A node that is not a serialized file is a raw .resS payload; leave it be.
    if (!rewritten.ok) continue;

    if (!ReplaceNodeData(nodes, data, i, rewritten.data)) {
      result.status = Status::Corrupt;
      result.message = "could not relay the archive around a rebuilt '" + nodes[i].path + "'";
      return result;
    }
    rebuilt++;
  }

  if (rebuilt == 0) {
    result.status = Status::Corrupt;
    result.message = "no SerializedFile inside the archive could be rebuilt";
    return result;
  }

  if (!WriteConverted(destPath, header, nodes, data, result)) return result;
  result.status = Status::Success;
  result.serializedFilesRetargeted = rebuilt;
  result.message = "rebuilt " + std::to_string(rebuilt) + " serialized file(s) through the rewriter";
  return result;
}

// R94F: native Android GLES shader/mesh transaction. No donor assets or
// global eye-camera changes. Refuse an entire shader if any variant or static
// mesh dependency is outside the replay ABI.
Result LowerNativeTriangleShaders(std::string const& sourcePath,std::string const& destPath) {
  using namespace SerializedFileParse;
  Result result; ArchiveHeader header;std::vector<DirectoryNode> nodes;
  std::vector<uint8_t> data;std::vector<TargetPlatformField> fields;
  auto reject=[&](std::string why){result.status=Status::Corrupt;result.message=std::move(why);return result;};
  if(sourcePath==destPath)return reject("separate native destination required");
  if(!LoadAndScan(sourcePath,header,nodes,data,fields,result))return result;
  if(fields.size()!=1||fields.front().value!=kBuildTargetAndroid)return reject("native replay requires one Android serialized file");
  bool const fullFlux=destPath.find("triangle-r133-full-")!=std::string::npos;
  bool const wire=NativeWireframe117::Bundle(destPath);bool const sweetFocused=NativeWireframe117::SweetBundle(destPath);size_t wireExpected=0;
  size_t totalShaders=0,totalPrograms=0,totalMeshes=0;std::string detail;
  for(size_t i=0;i<nodes.size();++i){
    if(nodes[i].offset>data.size()||nodes[i].size>data.size()-nodes[i].offset)return reject("bad node range");
    auto* nodeData=data.data()+nodes[i].offset;size_t nodeSize=nodes[i].size;
    auto file=InspectSerializedFile(nodeData,nodeSize,true);if(!file.isSerializedFile)continue;
    if(!file.parsed||!file.typeTreePresent)continue;
    std::map<int64_t,std::vector<uint8_t>> bodies;std::set<int64_t> shaderIds;
    auto meshBody=[&](MeshReadableFlag const& mesh)->std::vector<uint8_t>{
      if(!mesh.present||mesh.bodyOffset>nodeSize||mesh.bodySize>nodeSize-mesh.bodyOffset||mesh.fileOffset<mesh.bodyOffset||mesh.fileOffset-mesh.bodyOffset>=mesh.bodySize)return {};
      auto* begin=nodeData+mesh.bodyOffset;std::vector<uint8_t> body(begin,begin+mesh.bodySize);
      body[mesh.fileOffset-mesh.bodyOffset]=1;
      if(!mesh.streamSize)return body;
      if(mesh.streamSize>16u*1024u*1024u||mesh.streamSize%4||!mesh.vertexBytesOffset||mesh.vertexBytesOffset+4>mesh.streamFieldOffset||mesh.streamFieldOffset+mesh.streamFieldSize>mesh.bodySize||mesh.fileOffset-mesh.bodyOffset>=mesh.vertexBytesOffset||!mesh.streamPath.starts_with("archive:/")||ReadU32(body.data()+mesh.vertexBytesOffset,false)!=0)return {};
      auto leaf=mesh.streamPath.substr(mesh.streamPath.rfind('/')+1);auto stream=std::find_if(nodes.begin(),nodes.end(),[&](auto const& n){return n.path==leaf;});
      if(stream==nodes.end()||!leaf.ends_with(".resS")||stream->offset>data.size()||stream->size>data.size()-stream->offset||mesh.streamOffset>stream->size||mesh.streamSize>stream->size-mesh.streamOffset)return {};
      auto pathBytes=(mesh.streamPath.size()+3)&~size_t(3);if(mesh.streamFieldSize!=pathBytes+12&&mesh.streamFieldSize!=pathBytes+16)return {};
      auto empty=mesh.streamFieldSize-pathBytes;
      body.erase(body.begin()+mesh.streamFieldOffset,body.begin()+mesh.streamFieldOffset+mesh.streamFieldSize);
      body.insert(body.begin()+mesh.streamFieldOffset,empty,0);
      WriteU32(body.data()+mesh.vertexBytesOffset,mesh.streamSize,false);
      auto start=data.begin()+stream->offset+mesh.streamOffset;body.insert(body.begin()+mesh.vertexBytesOffset+4,start,start+mesh.streamSize);return body;
    };
    for(auto const& sh:file.shaders){
      if(fullFlux&&!NativeFluxRepair::GeometryShader(sh.name))continue;
      if(wire&&!WireframePolicy::Shader(sh.name))continue;
      if(sweetFocused&&sh.name!="Wireframe (Geometry Shader)")continue;
      if(wire)++wireExpected;
      auto decoded=DecodeShaderPrograms(nodeData,nodeSize,sh);if(!decoded.ok)continue;
      bool candidate=false;for(auto const& p:decoded.programs)if(!p.raw&&p.platform==kShaderPlatformGLES3Plus&&std::string_view(reinterpret_cast<char const*>(p.code.data()),p.code.size()).find("#ifdef GEOMETRY")!=std::string_view::npos)candidate=true;
      if(!candidate)continue;
      auto skip=[&](std::string const& why){detail+="; skip "+sh.name+": "+why;};
      if(sh.name.empty()||!sh.parsedFormRead||sh.programMaskOffsets.empty()||!sh.usePasses.empty()||!sh.grabTextures.empty()){skip("unsupported pass metadata");continue;}
      std::vector<BytePatch> patches;bool valid=true;
      for(auto const& [_,at]:sh.programMaskOffsets){if(at+4>nodeSize||ReadU32(nodeData+at,false)!=14){valid=false;break;}patches.push_back({at,{6,0,0,0}});}
      if(!valid){skip("mixed stage masks");continue;}
      size_t count=0;std::set<uint32_t> lowered;
      for(auto& p:decoded.programs){if(p.raw||p.platform!=kShaderPlatformGLES3Plus)continue;
        bool stereo=false,mono=false,instanced=false;uint32_t paramIndex=0;int refs=0;
        for(auto const& ref:sh.programRefs)if(ref.blobIndex==static_cast<uint32_t>(p.blobIndex)&&ref.gpuProgramType==p.programType){bool mv=false;if(wire&&refs&&paramIndex!=ref.parameterBlobIndex)valid=false;++refs;paramIndex=ref.parameterBlobIndex;for(auto k:ref.keywordIndices)if(k<sh.keywordNames.size()){if(sh.keywordNames[k]=="STEREO_MULTIVIEW_ON")mv=true;if(sh.keywordNames[k]=="INSTANCING_ON")instanced=true;}if(mv)stereo=true;else mono=true;if(ref.stage!=0||!ref.player||!ref.hasParameterBlob)valid=false;}
        if(!valid||stereo==mono||p.trailing.size()!=8||ReadU32(p.trailing.data()+4,false)!=0||(ReadU32(p.trailing.data(),false)&~0x77u)){valid=false;break;}
        std::string code(p.code.begin(),p.code.end());bool const fast=!fullFlux && (sourcePath.find(".r98f-outro-")!=std::string::npos || NativeFluxRepair::FullOutroBundle(sourcePath)) && NativeFluxRepair::GeometryShader(sh.name);
        bool const r100=fast && NativeFluxRepair::FullOutroBundle(sourcePath) && destPath.find("triangle-r100f-")!=std::string::npos;
        bool const r99=r100 || (fast && NativeFluxRepair::FullOutroBundle(sourcePath) && destPath.find("triangle-r99f-")!=std::string::npos);
        NativeGeometry::Result replay;
        if(wire){
          auto raw=std::find_if(decoded.programs.begin(),decoded.programs.end(),[&](auto const& q){return q.raw&&q.groupIndex==p.groupIndex&&q.blobIndex==static_cast<int>(paramIndex);});
          bool spatial=NativeWireframe117::Spatial(sh.name);
          if(!refs||raw==decoded.programs.end()||NativeWireframe117::Hash(raw->rawBytes)!=(spatial?NativeWireframe117::SpatialParams:NativeWireframe117::SimpleParams[(stereo?1:0)+(instanced?2:0)])){skip("unexpected native parameter ABI");valid=false;break;}
          replay=NativeWireframe117::Lower(sh.name,code,stereo,instanced,NativeWireframe117::SweetCornersBundle(destPath));
          if(replay.ok&&spatial){auto bytes=NativeWireframe117::SpatialStereoParameters();ProgramParameters params;if(!ParseParameterBlob(sh.parameterSchema,bytes.data(),bytes.size(),params)){skip("stereo metadata rejected");valid=false;break;}raw->rawBytes=std::move(bytes);}
        }else replay=NativeGeometry::Lower(code,stereo,fast,r99,r100);if(!replay.ok){skip(replay.why);valid=false;break;}
        p.code.assign(replay.source.begin(),replay.source.end());WriteU32(p.trailing.data(),0xff7u,false);lowered.insert(p.blobIndex);++count;
      }
      for(auto const& ref:sh.programRefs)if(GpuProgramIsGlslSource(ref.gpuProgramType)&&!lowered.contains(ref.blobIndex))valid=false;
      if(!valid||!count){skip("incomplete geometry variants or vertex ABI");continue;}
      std::set<int64_t> mats,used,meshIds;for(auto const& [m,id]:file.materialShaders)if(id==sh.pathID)mats.insert(m);
      for(auto const& [_,link]:file.renderLinks){bool found=false,other=false;for(auto m:link.materials){if(mats.contains(m)){found=true;used.insert(m);}else other=true;}if(found){if(other||(!wire&&!link.mesh)){valid=false;break;}if(link.mesh)meshIds.insert(link.mesh);}}
      if(!valid||(!wire&&(mats.empty()||used!=mats||meshIds.empty()))){skip("not exclusively static triangle mesh materials");continue;}
      std::map<int64_t,std::vector<uint8_t>> pending;
      for(auto id:meshIds){if(bodies.contains(id))continue;auto it=std::find_if(file.meshes.begin(),file.meshes.end(),[&](auto const& m){return m.pathID==id;});if(it==file.meshes.end()){valid=false;break;}auto body=meshBody(*it);if(body.empty()){valid=false;break;}pending.emplace(id,std::move(body));}
      if(!valid){skip("mesh data unavailable");continue;}
      auto store=EncodeShaderPrograms(sh.platforms,decoded.programs,decoded.layouts);
      auto body=BuildShaderObjectBody(nodeData,nodeSize,sh,sh.platforms,store,patches);
      if(!body.ok){skip(body.message);continue;}
      totalMeshes+=pending.size();bodies.merge(pending);bodies.emplace(sh.pathID,std::move(body.body));shaderIds.insert(sh.pathID);++totalShaders;totalPrograms+=count;detail+="; lowered "+sh.name+" ("+std::to_string(count)+")";
    }
    if(bodies.empty())continue;
    std::vector<ObjectEdit> edits;for(auto& [id,body]:bodies)edits.push_back({id,std::move(body)});
    auto rewritten=RewriteSerializedFile(nodeData,nodeSize,edits);if(!rewritten.ok)return reject(rewritten.message);
    auto check=InspectSerializedFile(rewritten.data.data(),rewritten.data.size(),true);
    for(auto id:shaderIds){auto it=std::find_if(check.shaders.begin(),check.shaders.end(),[&](auto const& s){return s.pathID==id;});if(it==check.shaders.end()||!DecodeShaderPrograms(rewritten.data.data(),rewritten.data.size(),*it).ok)return reject("shader roundtrip failed");for(auto const& [_,at]:it->programMaskOffsets)if(ReadU32(rewritten.data.data()+at,false)!=6)return reject("stage mask roundtrip failed");}
    for(auto const& edit:edits)if(!shaderIds.contains(edit.pathID)){auto it=std::find_if(check.meshes.begin(),check.meshes.end(),[&](auto const& m){return m.pathID==edit.pathID;});if(it==check.meshes.end()||!it->readable||it->streamSize)return reject("mesh roundtrip failed");}
    if(!ReplaceNodeData(nodes,data,i,rewritten.data))return reject("archive relayout failed");++result.serializedFilesRetargeted;
  }
  if(fullFlux && (totalShaders!=2 || totalPrograms!=28 || totalMeshes!=3))
    return reject("R133 full triangle transaction requires two shaders/28 programs/3 meshes"+detail);
  if(destPath.find("triangle-r100f-")!=std::string::npos && (totalShaders!=2 || totalPrograms!=28 || totalMeshes!=3))
    return reject("R100 compact transaction requires the complete known two-shader/28-program/3-mesh set"+detail);
  if(wire&&(totalShaders!=wireExpected||!(sweetFocused?(totalShaders==1&&totalPrograms==4&&totalMeshes==1):((totalShaders==3&&totalPrograms==6&&totalMeshes==1)||(totalShaders==1&&totalPrograms==1&&totalMeshes==0)))))return reject("incomplete exact native wireframe transaction"+detail);
  if(!totalShaders){result.status=Status::AlreadyAndroid;result.message="no compatible native triangle shader"+detail;return result;}
  if(!WriteConverted(destPath,header,nodes,data,result))return result;
  result.status=Status::Success;result.message="native triangle replay shaders="+std::to_string(totalShaders)+" programs="+std::to_string(totalPrograms)+" meshes="+std::to_string(totalMeshes)+detail;return result;
}

Result RepairFluxNativeShaders(std::string const& sourcePath, std::string const& destPath, unsigned flags) {
  using namespace NativeFluxRepair;
  Result result; ArchiveHeader header; std::vector<DirectoryNode> nodes;
  std::vector<uint8_t> data; std::vector<TargetPlatformField> fields;
  auto reject=[&](std::string reason){result.status=Status::Corrupt;result.message=std::move(reason);return result;};
  if(sourcePath==destPath || !flags || (flags&~65535u) || ((flags&(RippleView|RippleExact|RippleStable))&&!(flags&Ripple)) || ((flags&RippleStable)&&!(flags&RippleExact)) || ((flags&OutlineGuard)&&!(flags&OutlineStereo)) || ((flags&OutlineFast)&&!(flags&OutlineGuard)) || ((flags&OutroFast)&&!(flags&Shadow)) || ((flags&OutlinePlanarGuard)&&!(flags&OutlineFast)) || ((flags&GroundOutlineMask)&&(!(flags&OutlineFast)||(flags&OutlinePlanarGuard))))return reject("native Flux repair requires separate destination and valid flags");
  if(!LoadAndScan(sourcePath,header,nodes,data,fields,result))return result;
  if(fields.empty() || !std::all_of(fields.begin(),fields.end(),[](auto const& field){return field.value==kBuildTargetAndroid;}))
    return reject("native Flux repair requires Android source");
  size_t shadowCount=0,rippleCount=0,geometryCount=0,rippleViewCount=0,rippleExactCount=0,outlineCount=0,rippleStableCount=0,blackHoleCount=0,outlineGuardCount=0,outlineFastCount=0,portalCount=0,outroFogCount=0,planarCount=0,floorStereoCount=0,groundMarkCount=0,groundMaskCount=0,contractCount=0;
  std::set<std::string> repaired;
  for(size_t i=0;i<nodes.size();++i) {
    if(nodes[i].offset>data.size()||nodes[i].size>data.size()-nodes[i].offset)return reject("invalid archive node range");
    auto* nodeData=data.data()+nodes[i].offset;auto nodeSize=static_cast<size_t>(nodes[i].size);
    auto file=SerializedFileParse::InspectSerializedFile(nodeData,nodeSize,true);
    if(!file.isSerializedFile)continue;
    std::vector<SerializedFileParse::ObjectEdit> edits;
    for(auto const& shader:file.shaders) {
      bool shadow=(flags&Shadow)&&ShadowShader(shader.name);
      bool ripple=(flags&Ripple)&&shader.name=="Podium/ReflectiveWet";
      bool geo=(flags&Geometry)&&GeometryShader(shader.name);
      bool outline=(flags&OutlineStereo)&&shader.name=="PostProcessing/Outline";
      bool blackHole=(flags&BlackHoleStereo)&&shader.name=="BlackHole/BlackHole";
      bool portal=(flags&PortalHighlight)&&shader.name=="Library/PortalPeek";
      bool floor=(flags&LibraryFloorStereo)&&shader.name=="Library/ReflectiveFogPortal";
      bool ground=(flags&GroundOutlineMask)&&shader.name=="Desert/SandFog";
      bool contractPortal=(flags&NativeContracts)&&shader.name=="Library/PortalPeek";
      bool contractFloor=(flags&NativeContracts)&&shader.name=="Library/ReflectiveFogPortal";
      if(!shadow&&!ripple&&!geo&&!outline&&!blackHole&&!portal&&!floor&&!ground&&!contractPortal&&!contractFloor)continue;
      // The atlas fallback is valid only for the actual authored 4x4 material.
      if(ripple) {
        bool found=false;
        for(auto const& m:file.materialFeatures)if(m.shaderPathID==shader.pathID) {
          auto x=m.floats.find("_ColumnsX"),y=m.floats.find("_RowsY");
          if(x==m.floats.end()||y==m.floats.end()||x->second!=4.f||y->second!=4.f){ripple=false;break;}
          if(flags&RippleStable){auto a=m.floats.find("_AnimationSpeed"),b=m.floats.find("_BumpScale");if(a==m.floats.end()||b==m.floats.end()||a->second!=20.f||b->second!=0.1f){ripple=false;break;}}
          found=true;
        }
        if(!found)ripple=false;
      }
      if(!shadow&&!ripple&&!geo&&!outline&&!blackHole&&!portal&&!floor&&!ground&&!contractPortal&&!contractFloor)continue;
      auto decoded=SerializedFileParse::DecodeShaderPrograms(nodeData,nodeSize,shader);
      if(!decoded.ok)return reject("cannot decode native shader "+shader.name);
      bool changed=false;
      for(auto& p:decoded.programs) {
        if(p.raw||p.platform!=SerializedFileParse::kShaderPlatformGLES3Plus)continue;
        std::string code(p.code.begin(),p.code.end());size_t count=0;
        if(shadow) {count=RepairShadow(code);shadowCount+=count;
          if((flags&OutroFast)&&shader.name=="PostProcessing/VolumetricFog"){auto n=RepairOutroFog(code);outroFogCount+=n;count+=n;}}
        if(ripple) {count=RepairRipple(code);rippleCount+=count;
          if(count&&(flags&RippleExact)){auto exact=RepairRippleExact(code);if(!exact)return reject("ripple exact pattern did not match");rippleExactCount+=exact;count+=exact;}
          if(count&&(flags&RippleStable)){auto stable=RepairRippleStable(code);if(!stable)return reject("ripple stable pattern did not match");rippleStableCount+=stable;count+=stable;}
          if(count&&(flags&RippleView)){auto view=RepairRippleView(code);if(!view)return reject("ripple diagnostic pattern did not match");rippleViewCount+=view;count+=view;}
        }
        if(outline){auto n=RepairOutlineStereo(code);outlineCount+=n;count+=n;if(n&&(flags&OutlineGuard)){auto g=GuardOutlineStereo(code);if(!g)return reject("outline guard pattern did not match");outlineGuardCount+=g;count+=g;if(flags&OutlineFast){auto f=RepairOutlineFast(code);if(!f)return reject("fast library outline pattern did not match");outlineFastCount+=f;count+=f;if(flags&OutlinePlanarGuard){auto g=GuardOutlinePlanar(code);if(!g)return reject("planar library guard pattern did not match");planarCount+=g;count+=g;}}}}
        if(blackHole){auto n=RepairBlackHoleStereo(code);blackHoleCount+=n;count+=n;}
        if(portal||contractPortal){auto n=RepairPortalMath(code);contractCount+=n;count+=n;}
        if(portal){auto n=RepairPortalHighlight(code);portalCount+=n;count+=n;}
        if(floor||contractFloor){auto n=RepairLibraryFloorStereo(code);floorStereoCount+=n;count+=n;if(contractFloor)contractCount+=n;}
        if(outline||blackHole){auto n=RepairSignedOutlineProjection(code);count+=n;}
        if(ground){auto n=MarkLibraryGround(code);groundMarkCount+=n;count+=n;}
        if(outline&&(flags&GroundOutlineMask)&&code.find("vivify:r98f-library-nine-tap")!=std::string::npos){auto n=MaskLibraryGroundOutline(code);if(!n)return reject("ground outline mask pattern did not match");groundMaskCount+=n;count+=n;}
        if(geo) {
          bool stereo=false,mono=false;
          for(auto const& ref:shader.programRefs) {
            if(ref.blobIndex!=static_cast<uint32_t>(p.blobIndex)||ref.gpuProgramType!=p.programType)continue;
            bool mv=false;
            for(auto k:ref.keywordIndices)if(k<shader.keywordNames.size()&&shader.keywordNames[k]=="STEREO_MULTIVIEW_ON")mv=true;
            if(mv)stereo=true;else mono=true;
          }
          if(stereo&&!mono){count=RepairGeometry(code);geometryCount+=count;}
        }
        if(count){p.code.assign(code.begin(),code.end());changed=true;}
      }
      if(!changed)continue;
      auto store=SerializedFileParse::EncodeShaderPrograms(shader.platforms,decoded.programs,decoded.layouts);
      auto body=SerializedFileParse::BuildShaderObjectBody(nodeData,nodeSize,shader,shader.platforms,store);
      if(!body.ok)return reject("cannot rebuild native shader "+shader.name+": "+body.message);
      edits.push_back({shader.pathID,std::move(body.body)});repaired.insert(shader.name);
    }
    if(edits.empty())continue;
    auto rewritten=SerializedFileParse::RewriteSerializedFile(nodeData,nodeSize,edits);
    if(!rewritten.ok)return reject("native shader rewrite failed: "+rewritten.message);
    auto check=SerializedFileParse::InspectSerializedFile(rewritten.data.data(),rewritten.data.size());
    for(auto const& edit:edits) {
      auto it=std::find_if(check.shaders.begin(),check.shaders.end(),[&](auto const& sh){return sh.pathID==edit.pathID;});
      if(it==check.shaders.end()||!SerializedFileParse::DecodeShaderPrograms(rewritten.data.data(),rewritten.data.size(),*it).ok)
        return reject("native shader rewrite failed round-trip validation");
    }
    if(!ReplaceNodeData(nodes,data,i,rewritten.data))return reject("cannot relay native archive");
    ++result.serializedFilesRetargeted;
  }
  if(repaired.empty() || ((flags&NativeContracts)&&!contractCount))return reject("no matching native shader programs");
  if(((flags&Shadow)&&!shadowCount) || ((flags&Ripple)&&!rippleCount) || ((flags&Geometry)&&!geometryCount) || ((flags&RippleView)&&!rippleViewCount) || ((flags&RippleExact)&&!rippleExactCount) || ((flags&OutlineStereo)&&!outlineCount) || ((flags&RippleStable)&&!rippleStableCount) || ((flags&BlackHoleStereo)&&!blackHoleCount) || ((flags&OutlineGuard)&&!outlineGuardCount) || ((flags&OutlineFast)&&!outlineFastCount) || ((flags&PortalHighlight)&&!portalCount) || ((flags&OutroFast)&&!outroFogCount) || ((flags&OutlinePlanarGuard)&&!planarCount) || ((flags&LibraryFloorStereo)&&!floorStereoCount) || ((flags&GroundOutlineMask)&&(groundMarkCount!=2||groundMaskCount!=1)))
    return reject("requested native repair did not match expected shader source: shadow="+std::to_string(shadowCount)+" ripple="+std::to_string(rippleCount)+" geometry="+std::to_string(geometryCount));
  if(!WriteConverted(destPath,header,nodes,data,result))return result;
  result.status=Status::Success;
  result.message="native Flux GLES edits: shadow="+std::to_string(shadowCount)+" ripple="+std::to_string(rippleCount)+" geometry="+std::to_string(geometryCount)+" rippleView="+std::to_string(rippleViewCount)+" rippleExact="+std::to_string(rippleExactCount)+" outline="+std::to_string(outlineCount)+" rippleStable="+std::to_string(rippleStableCount)+" blackHole="+std::to_string(blackHoleCount)+" outlineGuard="+std::to_string(outlineGuardCount)+" outlineFast="+std::to_string(outlineFastCount)+" portal="+std::to_string(portalCount)+" outroFog="+std::to_string(outroFogCount)+" planarGuard="+std::to_string(planarCount)+" floorStereo="+std::to_string(floorStereoCount)+" groundMark="+std::to_string(groundMarkCount)+" groundMask="+std::to_string(groundMaskCount)+" contracts="+std::to_string(contractCount)+" shaders="+std::to_string(repaired.size());
  return result;
}

Result IsolateModelBundle(std::string const& sourcePath, std::string const& destPath) {
  Result result; ArchiveHeader header; std::vector<DirectoryNode> nodes;
  std::vector<uint8_t> data; std::vector<TargetPlatformField> fields;
  auto reject=[&](std::string message){result.status=Status::Corrupt;result.message=std::move(message);return result;};
  if(sourcePath==destPath)return reject("model isolation requires a separate destination");
  if(!LoadAndScan(sourcePath,header,nodes,data,fields,result))return result;
  if(fields.size()!=1||fields.front().value!=kBuildTargetAndroid)return reject("model isolation requires one Android serialized file");
  // The RSIH pack contains exactly one CAB with optional .resS and .resource
  // streams. Refuse unfamiliar layouts rather than guessing external links.
  std::string stem;
  for(auto const& node:nodes){
    if(node.path.size()<36||!node.path.starts_with("CAB-")||
       !std::all_of(node.path.begin()+4,node.path.begin()+36,[](unsigned char c){return std::isxdigit(c)!=0;}))return reject("unrecognized CAB name");
    if(stem.empty())stem=node.path.substr(0,36);
    if(!node.path.starts_with(stem)||(node.path.size()!=36&&node.path.substr(36)!=".resS"&&node.path.substr(36)!=".resource"))return reject("multiple or unrecognized CAB files");
    if(node.offset>data.size()||node.size>data.size()-node.offset)return reject("invalid CAB range");
  }
  auto serialized=std::find_if(nodes.begin(),nodes.end(),[&](auto const& n){return n.path==stem;});
  if(stem.empty()||serialized==nodes.end()||std::count_if(nodes.begin(),nodes.end(),[&](auto const& n){return n.path==stem;})!=1)return reject("missing or duplicate serialized CAB");
  auto field=FindTargetPlatform(data.data(),data.size(),static_cast<size_t>(serialized->offset),serialized->size);
  if(!field.found||field.value!=kBuildTargetAndroid)return reject("CAB is not an Android serialized file");
  // Use a full, separate deterministic identity rather than the single-digit
  // namespaces reserved for eye and blit companions.
  uint64_t a=1469598103934665603ull,b=7809847782465536322ull;
  for(unsigned char c:destPath){a=(a^c)*1099511628211ull;b=(b^(c+1u))*14029467366897019727ull;}
  char name[37];std::snprintf(name,sizeof(name),"CAB-%016llx%016llx",static_cast<unsigned long long>(a),static_cast<unsigned long long>(b));
  std::string replacement(name);if(replacement==stem)return reject("CAB identity collision");
  auto begin=data.begin()+static_cast<size_t>(serialized->offset),end=begin+static_cast<size_t>(serialized->size);
  size_t changed=0;
  // Only rewrite complete verified archive resource paths, with identical
  // lengths. Leave raw resource files byte-identical. Unknown old-CAB
  // references fail the operation, so a streamed texture cannot silently
  // point back into the currently loaded map's file.
  for(auto const& node:nodes){
    std::string oldPath="archive:/"+stem+"/"+node.path;
    std::string newPath="archive:/"+replacement+"/"+replacement+node.path.substr(stem.size());
    auto cursor=begin;
    while((cursor=std::search(cursor,end,oldPath.begin(),oldPath.end()))!=end){
      auto after=cursor+oldPath.size();
      if(after!=end&&*after!=0){++cursor;continue;} // longer resource path handled below
      std::copy(newPath.begin(),newPath.end(),cursor);cursor=after;++changed;
    }
  }
  if(std::search(begin,end,stem.begin(),stem.end())!=end)return reject("unrecognized reference to original CAB");
  for(auto& node:nodes)node.path.replace(0,stem.size(),replacement);
  if(!WriteConverted(destPath,header,nodes,data,result))return result;
  result.status=Status::Success;result.message="isolated model CAB; rebound "+std::to_string(changed)+" archive resource path(s)";return result;
}

Result ConvertToAndroid(std::string const& sourcePath, std::string const& destPath) {
  Result result;
  ArchiveHeader header;
  std::vector<DirectoryNode> nodes;
  std::vector<uint8_t> data;
  std::vector<TargetPlatformField> fields;
  if (!LoadAndScan(sourcePath, header, nodes, data, fields, result)) return result;

  for (auto const& field : fields) {
    if (field.value == kBuildTargetAndroid) continue;
    WriteU32(data.data() + field.offset, static_cast<uint32_t>(kBuildTargetAndroid), field.bigEndian);
    result.serializedFilesRetargeted++;
  }
  if (result.serializedFilesRetargeted == 0) {
    result.status = Status::AlreadyAndroid;
    result.message = "every SerializedFile already targets Android";
    return result;
  }

  if (!WriteConverted(destPath, header, nodes, data, result)) return result;

  result.status = Status::Success;
  result.message = "retargeted " + std::to_string(result.serializedFilesRetargeted) + " of " +
                   std::to_string(result.serializedFilesSeen) + " serialized file(s) from " +
                   result.sourcePlatform + " to Android";
  return result;
}

}
