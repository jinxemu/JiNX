// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstring>

#include <zstd.h>

#include "companion_assets/formats.h"
#include "companion_assets/zstd.h"

namespace CompanionAssets::Zstd {

namespace {

constexpr u8 Magic[4] = {0x28, 0xB5, 0x2F, 0xFD};
constexpr std::string_view DictNames[] = {"zs.zsdic", "pack.zsdic", "bcett.byml.zsdic"};

struct DCtxDeleter {
    void operator()(ZSTD_DCtx* d) const {
        ZSTD_freeDCtx(d);
    }
};

std::size_t Check(std::size_t r) {
    if (ZSTD_isError(r)) {
        throw FormatError(std::string{"zstd: "} + ZSTD_getErrorName(r));
    }
    return r;
}

std::vector<u8> Run(std::span<const u8> data, const ZSTD_DDict* ddict) {
    if (!IsZstd(data)) {
        throw FormatError("not a zstd frame");
    }
    std::unique_ptr<ZSTD_DCtx, DCtxDeleter> dctx{ZSTD_createDCtx()};
    if (!dctx) {
        throw FormatError("zstd: out of memory");
    }
    if (ddict != nullptr) {
        Check(ZSTD_DCtx_refDDict(dctx.get(), ddict));
    }
    std::vector<u8> out;
    const auto size = ZSTD_getFrameContentSize(data.data(), data.size());
    if (size != ZSTD_CONTENTSIZE_UNKNOWN && size != ZSTD_CONTENTSIZE_ERROR && size < (1ull << 31)) {
        out.reserve(static_cast<std::size_t>(size));
    }
    // The stream path: one or more frames, a wrong size field included
    ZSTD_inBuffer in{data.data(), data.size(), 0};
    constexpr std::size_t Chunk = 1 << 20;
    std::vector<u8> buf(Chunk);
    for (;;) {
        ZSTD_outBuffer ob{buf.data(), buf.size(), 0};
        const std::size_t r = Check(ZSTD_decompressStream(dctx.get(), &ob, &in));
        out.insert(out.end(), buf.begin(), buf.begin() + static_cast<long>(ob.pos));
        if (in.pos >= in.size && ob.pos < Chunk) {
            if (r != 0) {
                throw FormatError("zstd: truncated data");
            }
            break;
        }
    }
    return out;
}

std::string_view Basename(std::string_view name) {
    const auto slash = name.rfind('/');
    return slash == std::string_view::npos ? name : name.substr(slash + 1);
}

} // Anonymous namespace

bool IsZstd(std::span<const u8> data) {
    return data.size() >= 4 && std::memcmp(data.data(), Magic, 4) == 0;
}

std::vector<u8> Decompress(std::span<const u8> data, std::span<const u8> dictionary) {
    if (dictionary.empty()) {
        return Run(data, nullptr);
    }
    ZSTD_DDict* ddict = ZSTD_createDDict(dictionary.data(), dictionary.size());
    if (ddict == nullptr) {
        throw FormatError("zstd: bad dictionary");
    }
    try {
        auto out = Run(data, ddict);
        ZSTD_freeDDict(ddict);
        return out;
    } catch (...) {
        ZSTD_freeDDict(ddict);
        throw;
    }
}

struct ZsDic::Dict {
    explicit Dict(std::span<const u8> raw) : ddict{ZSTD_createDDict(raw.data(), raw.size())} {
        if (ddict == nullptr) {
            throw FormatError("zstd: bad dictionary");
        }
    }
    ~Dict() {
        ZSTD_freeDDict(ddict);
    }
    Dict(const Dict&) = delete;
    Dict& operator=(const Dict&) = delete;

    ZSTD_DDict* ddict; // read-only once made: shared by all threads
};

ZsDic::ZsDic(std::vector<u8> dic_pack) {
    if (IsZstd(dic_pack)) {
        dic_pack = Run(dic_pack, nullptr);
    }
    const Sarc sarc{std::move(dic_pack)};
    std::map<std::string, std::vector<u8>, std::less<>> raw;
    for (const auto& n : sarc.Names()) {
        const auto member = sarc.Get(n);
        raw[std::string{Basename(n)}] = std::vector<u8>(member.begin(), member.end());
    }
    std::string missing;
    for (const auto n : DictNames) {
        if (!raw.contains(n)) {
            missing += (missing.empty() ? "" : ", ") + std::string{n};
        }
    }
    if (!missing.empty()) {
        throw FormatError("ZsDic.pack without " + missing);
    }
    for (const auto n : DictNames) {
        dicts.emplace(std::string{n}, std::make_unique<Dict>(raw.find(n)->second));
    }
}

ZsDic::~ZsDic() = default;

std::string_view ZsDic::DictFor(std::string_view name) {
    const auto base = Basename(name);
    if (base.ends_with(".bcett.byml.zs")) {
        return "bcett.byml.zsdic";
    }
    if (base.ends_with(".pack.zs")) {
        return "pack.zsdic";
    }
    return "zs.zsdic";
}

std::vector<u8> ZsDic::Decompress(std::string_view name, std::span<const u8> data) const {
    return Run(data, dicts.find(DictFor(name))->second->ddict);
}

} // namespace CompanionAssets::Zstd
