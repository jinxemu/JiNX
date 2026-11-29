// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Mario Kart 8 Deluxe: the game profile (schema mk8dx/1). The files are plain (no zs); the
// courses' pictures and cameras are loose files in Course/<folder>/, the texts are in
// UI/<region><lang>/message.sarc; the icons and the race UI's pictures are in the UI packs. There
// is no Python builder for this game.

#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "companion_assets/bntx.h"
#include "companion_assets/builder.h"
#include "companion_assets/image.h"

namespace CompanionAssets::Mk8dx {

inline constexpr std::string_view Schema = "mk8dx/1";
inline constexpr std::string_view TitleId = "0100152000022000";

/// A file every RomFS of the game has (the course parameter table).
inline constexpr std::string_view RootMarker = "Common/Mush/Course.bin";

// ---- the course camera (Course/<folder>/course_mapcamera.bin) ------------------------------------

/// The record is a text-like file: 11 little-endian f32 (position, target, up, width, height),
/// then a line feed (some files have a carriage return before it). Bytes after the 44th are
/// ignored.
inline constexpr std::size_t CameraRecordSize = 44;

/// An orthographic camera: it looks from `position` to `target` (the position only gives the
/// viewing direction), `up` is a direction (not always of length 1), and the picture shows
/// `width` x `height` world units around the target.
struct MapCamera {
    std::array<double, 3> position{};
    std::array<double, 3> target{};
    std::array<double, 3> up{};
    double width = 0;
    double height = 0;
};

/// The record's camera. Throws FormatError when the file is too short, a number is not finite,
/// the size is not positive, or the camera has no direction (position = target, or up parallel
/// to the viewing direction).
MapCamera ParseMapCamera(std::span<const u8> data);

/// u = a*x + b*y + c*z + d, v = e*x + f*y + g*z + h, in pixels of a picture (v down).
using ToMap = std::array<std::array<double, 4>, 2>;

/// The camera's orthographic projection onto a picture of tex_w x tex_h pixels, as one affine
/// step: with F = normalize(target - position), R = normalize(cross(F, up)), U = cross(R, F):
///   u = (0.5 + dot(P - target, R) / width) * tex_w
///   v = (0.5 - dot(P - target, U) / height) * tex_h
/// Double arithmetic. `y_scale` multiplies the world height the picture is drawn with (the y
/// coefficients b and f only; 1 for nearly every course, see the courses part).
ToMap ProjectToMap(const MapCamera& camera, int tex_w, int tex_h, double y_scale = 1.0);
/// toMap applied to a world position: {u, v}.
std::array<double, 2> Apply(const ToMap& to_map, double x, double y, double z);

/// The part of a picture that holds the course, in pixels: the box of the drawn pixels (alpha
/// above 0) grown by 2 percent of its larger side on every side, made square around its center,
/// and moved inside the picture (smaller than the picture's smaller side when it must be).
/// nullopt when nothing is drawn.
struct Fit {
    double u0 = 0, v0 = 0, u1 = 0, v1 = 0;
};
std::optional<Fit> FitOf(const Image& picture);

/// A course map picture `factor` times larger with crisp edges (upscale.cpp): the road (the opaque
/// pixels) is enlarged with a bicubic filter and its outline becomes a distance-field edge,
/// anti-aliased over 1.5 output pixels; the soft glow around it is the source's own alpha and color
/// enlarged smoothly. Deterministic; pixels inside the outline are opaque, pixels far outside are as
/// transparent as the source.
Image CrispUpscale(const Image& src, int factor);

// ---- keys, texts and textures the parts share ------------------------------------------------------

/// The key of a name in the output: lower-cased, every character outside a-z, 0-9 and _ replaced
/// by _. Course folders, drivers, items and cups all get their keys this way.
std::string SafeKey(std::string_view name);

/// A texture's name without the format mark the game appends ("tc_Item_Star^l" is "tc_Item_Star").
std::string_view TextureBase(std::string_view name);

/// A driver's icon: key = the texture's name after "tc_MapChara_" without its variant digits,
/// lower-cased (tc_MapChara_Yoshi03^l: "yoshi", variant 3; tc_MapChara_Mario^l: "mario", 0).
/// nullopt for any other texture.
struct DriverIcon {
    std::string key;
    int variant = 0;
};
std::optional<DriverIcon> DriverIconOf(std::string_view texture);

/// An item's icon: the key is the texture's name after "tc_Item_", lower-cased. nullopt for any
/// other texture.
std::optional<std::string> ItemKeyOf(std::string_view texture);

/// message labels of Common.msbt: label number (as text) -> text.
using Labels = std::map<std::string, std::string, std::less<>>;

/// The game's own texts: Common.msbt of the first UI/<region><lang>/message.sarc that has it
/// (USen, then EUen). `language` is empty and `labels` too when there is none.
struct Texts {
    Labels labels;
    std::string language;
    /// The label's text; empty when the game has none.
    std::string Get(int label) const;
};
Texts LoadTexts(GameFiles& files);
/// The message packs that exist (their paths), for InputFiles.
std::vector<std::string> TextFiles(GameFiles& files);

/// A language-specific UI archive (UI/<region><lang>/<file>): the first language that has it
/// (USen, then EUen); empty when none does.
std::string LocalizedPack(GameFiles& files, std::string_view file);

/// Writes a PNG; throws when it cannot be written.
void WriteImage(const std::filesystem::path& path, const Image& image, int level);
/// True when the file is a PNG.
bool IsPng(const std::filesystem::path& path);

/// The textures of a layout pack's picture archive: `pack` is a plain UI archive
/// (UI/cmn/race.sarc) and `member` a Yaz0 layout pack in it (rc_L_ItemBox_00.szs), which holds
/// one BNTX under a hash name. Texture name (with its format mark) -> texture.
std::map<std::string, Bntx::Texture, std::less<>> LayoutTextures(GameFiles& files,
                                                                 std::string_view pack,
                                                                 std::string_view member);

/// A texture's pixels, as the game stores them.
Image TexturePicture(const Bntx::Texture& texture);

/// Removes the files of `dir` (recursively) that are not in `keep` (paths relative to dir).
void RemoveStale(const std::filesystem::path& dir, const std::set<std::string>& keep);

// ---- the cups --------------------------------------------------------------------------------------

struct CupRow {
    std::string_view key;  // courses.json's "cup"
    std::string_view icon; // the cup icon texture's name between "ym_CupIcon" and "_130x130"
    int label;             // the cup's name in Common.msbt
};
/// The 24 cups in the game's order: the 12 base cups, then the 12 Booster cups.
std::span<const CupRow> CupRows();
/// The cup's name label; 0 for a key that is not a cup.
int CupLabel(std::string_view cup);

// ---- the courses ---------------------------------------------------------------------------------

/// The key a course folder gets in the output (courses.json, courses/<key>/): SafeKey.
std::string CourseKey(std::string_view folder);

std::unique_ptr<Part> MakeCoursesPart(const Json& options);
std::unique_ptr<Part> MakeRacersPart(const Json& options);
std::unique_ptr<Part> MakeItemsPart(const Json& options);
std::unique_ptr<Part> MakeCupsPart(const Json& options);
std::unique_ptr<Part> MakeThemePart(const Json& options);

/// The profile: courses, racers, items, cups, theme.
const Profile& GetProfile();

} // namespace CompanionAssets::Mk8dx
