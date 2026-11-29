// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <fstream>
#include <sstream>
#include <system_error>

#include "steam_shortcuts/appid.h"
#include "steam_shortcuts/vdf.h"

namespace Jinx::SteamShortcuts::Vdf {

namespace fs = std::filesystem;

namespace {

constexpr uint8_t EndByte = 0x08;
// shortcuts.vdf of some Steam builds ends a map with 0x0B instead of 0x08.
constexpr uint8_t AltEndByte = 0x0B;

bool EqualsNoCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) ==
                      std::tolower(static_cast<unsigned char>(y));
           });
}

std::size_t ScalarSize(Type type) {
    switch (type) {
    case Type::Int32:
    case Type::Float32:
    case Type::Pointer:
    case Type::Color:
        return 4;
    case Type::UInt64:
    case Type::Int64:
        return 8;
    default:
        return 0;
    }
}

class Reader {
public:
    explicit Reader(std::string_view data_) : data{data_} {}

    std::optional<std::vector<Node>> Entries(int depth) {
        if (depth > 32) {
            return std::nullopt;
        }
        std::vector<Node> out;
        for (;;) {
            if (pos >= data.size()) {
                return std::nullopt;
            }
            const auto kind = static_cast<uint8_t>(data[pos++]);
            if (kind == EndByte || kind == AltEndByte) {
                return out;
            }
            Node node;
            node.type = static_cast<Type>(kind);
            auto key = CString();
            if (!key) {
                return std::nullopt;
            }
            node.key = std::move(*key);
            switch (node.type) {
            case Type::Map: {
                auto children = Entries(depth + 1);
                if (!children) {
                    return std::nullopt;
                }
                node.children = std::move(*children);
                break;
            }
            case Type::String: {
                auto text = CString();
                if (!text) {
                    return std::nullopt;
                }
                node.value = std::move(*text);
                break;
            }
            case Type::WideString: {
                // UTF-16LE up to a 16-bit zero; kept raw (with the terminator) for the writer.
                const std::size_t start = pos;
                while (pos + 1 < data.size() && (data[pos] != 0 || data[pos + 1] != 0)) {
                    pos += 2;
                }
                if (pos + 1 >= data.size()) {
                    return std::nullopt;
                }
                pos += 2;
                node.value = std::string{data.substr(start, pos - start)};
                break;
            }
            default: {
                const std::size_t size = ScalarSize(node.type);
                if (size == 0 || pos + size > data.size()) {
                    return std::nullopt;
                }
                node.value = std::string{data.substr(pos, size)};
                pos += size;
            }
            }
            out.push_back(std::move(node));
        }
    }

    std::size_t pos{};

private:
    std::optional<std::string> CString() {
        const auto end = data.find('\0', pos);
        if (end == std::string_view::npos) {
            return std::nullopt;
        }
        std::string s{data.substr(pos, end - pos)};
        pos = end + 1;
        return s;
    }

    std::string_view data;
};

void WriteEntries(std::string& out, const std::vector<Node>& nodes) {
    for (const auto& n : nodes) {
        out.push_back(static_cast<char>(n.type));
        out += n.key;
        out.push_back('\0');
        switch (n.type) {
        case Type::Map:
            WriteEntries(out, n.children);
            break;
        case Type::String:
            out += n.value;
            out.push_back('\0');
            break;
        default:
            out += n.value;
        }
    }
    out.push_back(static_cast<char>(EndByte));
}

std::string LittleEndian32(uint32_t v) {
    std::string s(4, '\0');
    for (int i = 0; i < 4; ++i) {
        s[static_cast<std::size_t>(i)] = static_cast<char>((v >> (8 * i)) & 0xFF);
    }
    return s;
}

// ---- text KeyValues ----

class TextLexer {
public:
    enum class Kind { String, Open, Close, End };

    explicit TextLexer(std::string_view text_) : text{text_} {}

    Kind Next(std::string& out) {
        SkipSpaceAndComments();
        if (pos >= text.size()) {
            return Kind::End;
        }
        const char c = text[pos];
        if (c == '{') {
            ++pos;
            return Kind::Open;
        }
        if (c == '}') {
            ++pos;
            return Kind::Close;
        }
        out.clear();
        if (c == '"') {
            ++pos;
            while (pos < text.size() && text[pos] != '"') {
                char ch = text[pos++];
                if (ch == '\\' && pos < text.size()) {
                    const char esc = text[pos++];
                    ch = esc == 'n' ? '\n' : esc == 't' ? '\t' : esc;
                }
                out.push_back(ch);
            }
            ++pos;
            return Kind::String;
        }
        while (pos < text.size() && !std::isspace(static_cast<unsigned char>(text[pos])) &&
               text[pos] != '{' && text[pos] != '}' && text[pos] != '"') {
            out.push_back(text[pos++]);
        }
        return Kind::String;
    }

private:
    void SkipSpaceAndComments() {
        while (pos < text.size()) {
            if (std::isspace(static_cast<unsigned char>(text[pos]))) {
                ++pos;
            } else if (text.compare(pos, 2, "//") == 0) {
                while (pos < text.size() && text[pos] != '\n') {
                    ++pos;
                }
            } else {
                break;
            }
        }
    }

    std::string_view text;
    std::size_t pos{};
};

// Reads entries until a closing brace or the end. Returns false on a syntax error.
bool ReadTextBlock(TextLexer& lex, std::vector<TextNode>& out, int depth) {
    if (depth > 32) {
        return false;
    }
    for (;;) {
        std::string key;
        auto kind = lex.Next(key);
        if (kind == TextLexer::Kind::Close || kind == TextLexer::Kind::End) {
            return kind == TextLexer::Kind::Close || depth == 0;
        }
        if (kind != TextLexer::Kind::String) {
            return false;
        }
        TextNode node;
        node.key = std::move(key);
        std::string value;
        kind = lex.Next(value);
        if (kind == TextLexer::Kind::Open) {
            node.is_block = true;
            const bool ok = ReadTextBlock(lex, node.children, depth + 1);
            out.push_back(std::move(node));
            if (!ok) {
                return false;
            }
            continue;
        }
        if (kind != TextLexer::Kind::String) {
            return false;
        }
        node.value = std::move(value);
        out.push_back(std::move(node));
    }
}

} // namespace

Node* Node::Find(std::string_view k) {
    for (auto& c : children) {
        if (EqualsNoCase(c.key, k)) {
            return &c;
        }
    }
    return nullptr;
}

const Node* Node::Find(std::string_view k) const {
    return const_cast<Node*>(this)->Find(k);
}

std::optional<uint32_t> Node::AsUInt32() const {
    if (type != Type::Int32 || value.size() != 4) {
        return std::nullopt;
    }
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) {
        v = (v << 8) | static_cast<uint8_t>(value[static_cast<std::size_t>(i)]);
    }
    return v;
}

std::string Node::AsString() const {
    return type == Type::String ? value : std::string{};
}

Node Node::MakeString(std::string key, std::string text) {
    return Node{std::move(key), Type::String, std::move(text), {}};
}

Node Node::MakeInt32(std::string key, uint32_t v) {
    return Node{std::move(key), Type::Int32, LittleEndian32(v), {}};
}

Node Node::MakeMap(std::string key) {
    return Node{std::move(key), Type::Map, {}, {}};
}

std::optional<std::vector<Node>> ParseBinary(std::string_view data) {
    Reader reader{data};
    return reader.Entries(0);
}

std::string WriteBinary(const std::vector<Node>& nodes) {
    std::string out;
    WriteEntries(out, nodes);
    return out;
}

std::string Quote(std::string_view path) {
    if (path.empty()) {
        return {};
    }
    return "\"" + std::string{path} + "\"";
}

std::string Unquote(std::string_view value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
    }
    return std::string{value};
}

std::vector<Shortcut> ShortcutsFromNodes(const std::vector<Node>& doc) {
    std::vector<Shortcut> out;
    const Node* map = nullptr;
    for (const auto& n : doc) {
        if (n.type == Type::Map && EqualsNoCase(n.key, "shortcuts")) {
            map = &n;
            break;
        }
    }
    if (map == nullptr) {
        return out;
    }
    for (const auto& entry : map->children) {
        if (entry.type != Type::Map) {
            continue;
        }
        Shortcut s;
        const auto str = [&](std::string_view key) {
            const Node* f = entry.Find(key);
            return f != nullptr ? f->AsString() : std::string{};
        };
        s.name = str("AppName");
        s.exe = Unquote(str("Exe"));
        s.start_dir = Unquote(str("StartDir"));
        s.launch_options = str("LaunchOptions");
        s.icon = str("icon");
        if (const Node* tags = entry.Find("tags"); tags != nullptr && tags->type == Type::Map) {
            for (const auto& t : tags->children) {
                if (t.type == Type::String) {
                    s.tags.push_back(t.value);
                }
            }
        }
        const Node* id = entry.Find("appid");
        const auto appid = id != nullptr ? id->AsUInt32() : std::nullopt;
        s.appid = appid && *appid != 0 ? *appid : ShortcutAppId(s.exe, s.name);
        out.push_back(std::move(s));
    }
    return out;
}

Node NodeFromShortcut(const Shortcut& s, std::size_t index) {
    Node entry = Node::MakeMap(std::to_string(index));
    auto& c = entry.children;
    c.push_back(Node::MakeInt32("appid", s.appid != 0 ? s.appid : ShortcutAppId(s.exe, s.name)));
    c.push_back(Node::MakeString("AppName", s.name));
    c.push_back(Node::MakeString("Exe", Quote(s.exe)));
    c.push_back(Node::MakeString("StartDir", Quote(s.start_dir)));
    c.push_back(Node::MakeString("icon", s.icon));
    c.push_back(Node::MakeString("ShortcutPath", ""));
    c.push_back(Node::MakeString("LaunchOptions", s.launch_options));
    c.push_back(Node::MakeInt32("IsHidden", 0));
    c.push_back(Node::MakeInt32("AllowDesktopConfig", 1));
    c.push_back(Node::MakeInt32("AllowOverlay", 1));
    c.push_back(Node::MakeInt32("OpenVR", 0));
    c.push_back(Node::MakeInt32("Devkit", 0));
    c.push_back(Node::MakeString("DevkitGameID", ""));
    c.push_back(Node::MakeInt32("DevkitOverrideAppID", 0));
    c.push_back(Node::MakeInt32("LastPlayTime", 0));
    c.push_back(Node::MakeString("FlatpakAppID", ""));
    c.push_back(Node::MakeString("sortas", ""));
    Node tags = Node::MakeMap("tags");
    for (std::size_t i = 0; i < s.tags.size(); ++i) {
        tags.children.push_back(Node::MakeString(std::to_string(i), s.tags[i]));
    }
    c.push_back(std::move(tags));
    return entry;
}

Node& ShortcutsMap(std::vector<Node>& doc) {
    for (auto& n : doc) {
        if (n.type == Type::Map && EqualsNoCase(n.key, "shortcuts")) {
            return n;
        }
    }
    doc.push_back(Node::MakeMap("shortcuts"));
    return doc.back();
}

const TextNode* TextNode::Find(std::string_view k) const {
    for (const auto& c : children) {
        if (EqualsNoCase(c.key, k)) {
            return &c;
        }
    }
    return nullptr;
}

const TextNode* TextNode::FindPath(std::initializer_list<std::string_view> keys) const {
    const TextNode* node = this;
    for (const auto k : keys) {
        node = node->Find(k);
        if (node == nullptr) {
            return nullptr;
        }
    }
    return node;
}

TextNode ParseText(std::string_view text) {
    TextNode root;
    root.is_block = true;
    TextLexer lex{text};
    ReadTextBlock(lex, root.children, 0);
    return root;
}

std::optional<std::string> ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    if (in.bad()) {
        return std::nullopt;
    }
    return ss.str();
}

bool WriteFileAtomic(const fs::path& path, std::string_view data, bool backup) {
    std::error_code ec;
    if (path.has_parent_path()) {
        fs::create_directories(path.parent_path(), ec);
    }
    if (backup && fs::exists(path, ec)) {
        fs::path copy = path;
        copy += ".JiNX-backup";
        // The backup's name before the rename to JiNX (migration) keeps the first state too
        fs::path copy_before_jinx = path;
        copy_before_jinx += ".edinx-backup";
        if (!fs::exists(copy, ec) && !fs::exists(copy_before_jinx, ec)) {
            fs::copy_file(path, copy, ec);
            if (ec) {
                return false;
            }
        }
    }
#ifdef _WIN32
    fs::path tmp = path;
    tmp += ".JiNX-tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.flush();
        if (!out) {
            out.close();
            fs::remove(tmp, ec);
            return false;
        }
    }
#else
    // A temporary name of its own (two writers never share one), on the disk before the
    // rename, so a power loss leaves the old file or the new one
    std::string name = path.string() + ".JiNX-tmp-XXXXXX";
    const int fd = mkstemp(name.data());
    if (fd < 0) {
        return false;
    }
    const fs::path tmp = name;
    bool written = true;
    for (std::size_t done = 0; written && done < data.size();) {
        const ssize_t n = write(fd, data.data() + done, data.size() - done);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        written = n > 0;
        done += written ? static_cast<std::size_t>(n) : 0;
    }
    written = written && fchmod(fd, 0644) == 0 && fsync(fd) == 0;
    written = close(fd) == 0 && written;
    if (!written) {
        fs::remove(tmp, ec);
        return false;
    }
#endif
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
#ifndef _WIN32
    // The rename itself on the disk too
    if (const int dir = open(path.has_parent_path() ? path.parent_path().c_str() : ".",
                             O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        dir >= 0) {
        fsync(dir);
        close(dir);
    }
#endif
    return true;
}

} // namespace Jinx::SteamShortcuts::Vdf
