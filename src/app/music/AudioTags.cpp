#include "app/music/AudioTags.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace AudioTags {

    namespace {
        using Bytes = std::string;

        std::u16string utf16(const std::string& text) {
            std::u16string out;
            for (size_t i = 0; i < text.size();) {
                unsigned char lead = (unsigned char) text[i];
                char32_t code = 0;
                int extra = 0;
                if (lead < 0x80) {
                    code = lead;
                } else if ((lead >> 5) == 0x6) {
                    code = lead & 0x1F;
                    extra = 1;
                } else if ((lead >> 4) == 0xE) {
                    code = lead & 0x0F;
                    extra = 2;
                } else if ((lead >> 3) == 0x1E) {
                    code = lead & 0x07;
                    extra = 3;
                } else {
                    i++;
                    continue;
                }
                if (i + (size_t) extra >= text.size()) {
                    break;
                }
                for (int k = 1; k <= extra; k++) {
                    code = (code << 6) | ((unsigned char) text[i + (size_t) k] & 0x3F);
                }
                i += (size_t) extra + 1;
                if (code >= 0x10000) {
                    code -= 0x10000;
                    out.push_back((char16_t) (0xD800 + (code >> 10)));
                    out.push_back((char16_t) (0xDC00 + (code & 0x3FF)));
                } else {
                    out.push_back((char16_t) code);
                }
            }
            return out;
        }

        void bigEndian(Bytes& out, std::uint32_t value, int bytes) {
            for (int i = bytes - 1; i >= 0; i--) {
                out.push_back((char) ((value >> (i * 8)) & 0xFF));
            }
        }

        void littleEndian(Bytes& out, std::uint32_t value) {
            for (int i = 0; i < 4; i++) {
                out.push_back((char) ((value >> (i * 8)) & 0xFF));
            }
        }

        std::string joined(const std::vector<std::string>& names, const std::string& separator) {
            std::string out;
            for (const std::string& name : names) {
                if (name.empty()) {
                    continue;
                }
                if (!out.empty()) {
                    out += separator;
                }
                out += name;
            }
            return out;
        }

        std::string mimeOf(const std::string& image) {
            if (image.size() >= 8 && (unsigned char) image[0] == 0x89 && image[1] == 'P' && image[2] == 'N' &&
                image[3] == 'G') {
                return "image/png";
            }
            return "image/jpeg";
        }

        void appendUtf16(Bytes& body, const std::string& value) {
            body.push_back((char) 0xFF);
            body.push_back((char) 0xFE);
            for (char16_t unit : utf16(value)) {
                body.push_back((char) (unit & 0xFF));
                body.push_back((char) (unit >> 8));
            }
        }

        void frame(Bytes& frames, const char* id, const Bytes& body) {
            frames.append(id, 4);
            bigEndian(frames, (std::uint32_t) body.size(), 4);
            frames.push_back(0);
            frames.push_back(0);
            frames += body;
        }

        void textFrame(Bytes& frames, const char* id, const std::string& value) {
            if (!value.empty()) {
                Bytes body(1, 0x01);
                appendUtf16(body, value);
                frame(frames, id, body);
            }
        }

        bool copyBytes(std::ifstream& in, std::ofstream& out, std::streamoff remaining = -1) {
            char buffer[1 << 16];
            while (remaining != 0) {
                constexpr std::streamoff capacity = sizeof(buffer);
                in.read(buffer, remaining < 0 ? capacity : std::min(remaining, capacity));
                std::streamsize got = in.gcount();
                if (got <= 0) {
                    return remaining < 0 && in.eof() && !in.bad();
                }
                out.write(buffer, got);
                if (!out) {
                    return false;
                }
                if (remaining > 0) {
                    remaining -= got;
                }
            }
            return true;
        }

        bool mp3(std::ifstream& in, std::ofstream& out, const Info& info) {
            char head[10] = {};
            in.seekg(0);
            in.read(head, 10);
            std::streamoff skip = 0;
            if (in.gcount() == 10 && head[0] == 'I' && head[1] == 'D' && head[2] == '3') {
                std::uint32_t size = ((std::uint32_t) (head[6] & 0x7F) << 21) |
                        ((std::uint32_t) (head[7] & 0x7F) << 14) | ((std::uint32_t) (head[8] & 0x7F) << 7) |
                        (std::uint32_t) (head[9] & 0x7F);
                skip = 10 + (std::streamoff) size + ((head[5] & 0x10) != 0 ? 10 : 0);
            }
            Bytes frames;
            textFrame(frames, "TIT2", info.title);
            textFrame(frames, "TPE1", joined(info.artists, "/"));
            textFrame(frames, "TALB", info.album);
            if (!info.lyrics.empty()) {
                Bytes body = "\x01und";
                appendUtf16(body, "");
                body.append(2, '\0');
                appendUtf16(body, info.lyrics);
                frame(frames, "USLT", body);
            }
            if (!info.comment.empty()) {
                Bytes body;
                body.push_back(0);
                body += "XXX";
                body.push_back(0);
                body += info.comment;
                frame(frames, "COMM", body);
            }
            if (!info.cover.empty()) {
                Bytes body;
                body.push_back(0);
                body += mimeOf(info.cover);
                body.push_back(0);
                body.push_back((char) 0x03);
                body.push_back(0);
                body += info.cover;
                frame(frames, "APIC", body);
            }
            std::uint32_t size = (std::uint32_t) frames.size();
            Bytes header = "ID3";
            header.push_back((char) 0x03);
            header.push_back(0);
            header.push_back(0);
            header.push_back((char) ((size >> 21) & 0x7F));
            header.push_back((char) ((size >> 14) & 0x7F));
            header.push_back((char) ((size >> 7) & 0x7F));
            header.push_back((char) (size & 0x7F));
            out.write(header.data(), (std::streamsize) header.size());
            out.write(frames.data(), (std::streamsize) frames.size());
            in.clear();
            in.seekg(skip);
            return copyBytes(in, out);
        }

        bool flac(std::ifstream& in, std::ofstream& out, const Info& info) {
            in.seekg(4);
            std::vector<std::pair<int, Bytes>> blocks;
            bool last = false;
            while (!last) {
                unsigned char head[4] = {};
                in.read((char*) head, 4);
                if (in.gcount() != 4) {
                    return false;
                }
                last = (head[0] & 0x80) != 0;
                int type = head[0] & 0x7F;
                std::uint32_t length = ((std::uint32_t) head[1] << 16) | ((std::uint32_t) head[2] << 8) | head[3];
                Bytes data(length, '\0');
                in.read(data.data(), (std::streamsize) length);
                if ((std::uint32_t) in.gcount() != length) {
                    return false;
                }
                if (type != 1 && type != 4 && type != 6) {
                    blocks.emplace_back(type, std::move(data));
                }
            }
            if (blocks.empty() || blocks.front().first != 0) {
                return false;
            }
            Bytes comment;
            const std::string vendor = "B Music";
            littleEndian(comment, (std::uint32_t) vendor.size());
            comment += vendor;
            std::vector<std::string> fields;
            if (!info.title.empty()) {
                fields.push_back("TITLE=" + info.title);
            }
            for (const std::string& artist : info.artists) {
                if (!artist.empty()) {
                    fields.push_back("ARTIST=" + artist);
                }
            }
            if (!info.album.empty()) {
                fields.push_back("ALBUM=" + info.album);
            }
            if (!info.comment.empty()) {
                fields.push_back("DESCRIPTION=" + info.comment);
            }
            if (!info.lyrics.empty()) {
                fields.push_back("LYRICS=" + info.lyrics);
            }
            littleEndian(comment, (std::uint32_t) fields.size());
            for (const std::string& field : fields) {
                littleEndian(comment, (std::uint32_t) field.size());
                comment += field;
            }
            if (comment.size() >= (1u << 24)) {
                return false;
            }
            blocks.emplace_back(4, std::move(comment));
            if (!info.cover.empty() && info.cover.size() < (1u << 24) - 64) {
                Bytes picture;
                std::string mime = mimeOf(info.cover);
                bigEndian(picture, 3, 4);
                bigEndian(picture, (std::uint32_t) mime.size(), 4);
                picture += mime;
                bigEndian(picture, 0, 4);
                for (int i = 0; i < 4; i++) {
                    bigEndian(picture, 0, 4);
                }
                bigEndian(picture, (std::uint32_t) info.cover.size(), 4);
                picture += info.cover;
                blocks.emplace_back(6, std::move(picture));
            }
            out.write("fLaC", 4);
            for (size_t i = 0; i < blocks.size(); i++) {
                Bytes head;
                head.push_back((char) ((i + 1 == blocks.size() ? 0x80 : 0x00) | blocks[i].first));
                bigEndian(head, (std::uint32_t) blocks[i].second.size(), 3);
                out.write(head.data(), 4);
                out.write(blocks[i].second.data(), (std::streamsize) blocks[i].second.size());
            }
            return copyBytes(in, out);
        }

        std::uint32_t atomSize(const char* data) {
            auto p = (const unsigned char*) data;
            return ((std::uint32_t) p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
        }

        Bytes atom(std::string_view type, const Bytes& body) {
            Bytes box;
            bigEndian(box, (std::uint32_t) body.size() + 8, 4);
            box += type;
            box += body;
            return box;
        }

        bool setLyricsAtom(Bytes& body, const std::string& lyrics, int depth = 0) {
            constexpr std::string_view path[] = {"udta", "meta", "ilst", "\xA9lyr"};
            const auto type = path[depth];
            size_t pos = type == "ilst" ? 4 : 0;
            if (pos > body.size()) {
                return false;
            }
            size_t size = 0;
            while (pos < body.size()) {
                if (body.size() - pos < 8) {
                    return false;
                }
                size = atomSize(body.data() + pos);
                if (size < 8 || size > body.size() - pos) {
                    return false;
                }
                if (body.compare(pos + 4, 4, type) == 0) {
                    break;
                }
                pos += size;
                size = 0;
            }
            Bytes child;
            if (type == "\xA9lyr") {
                Bytes data;
                bigEndian(data, 1, 4);
                bigEndian(data, 0, 4);
                child = atom("data", data + lyrics);
            } else {
                if (size != 0) {
                    child = body.substr(pos + 8, size - 8);
                } else if (type == "meta") {
                    child = Bytes(4, '\0') + atom("hdlr", Bytes(8, '\0') + "mdirappl" + Bytes(9, '\0'));
                }
                if (!setLyricsAtom(child, lyrics, depth + 1)) {
                    return false;
                }
            }
            body.replace(pos, size, atom(type, child));
            return true;
        }

        bool m4a(std::ifstream& in, std::ofstream& out, const std::string& lyrics) {
            in.seekg(0, std::ios::end);
            std::streamoff remaining = in.tellg();
            in.seekg(0);
            Bytes movie;
            while (remaining > 0) {
                char header[8];
                if (!in.read(header, 8)) {
                    return false;
                }
                std::streamoff size = atomSize(header);
                std::string_view type(header + 4, 4);
                if (size < 8 || size > remaining || type == "moof") {
                    return false;
                }
                remaining -= size;
                if (type == "moov") {
                    if (!movie.empty() || size > 32 * 1024 * 1024 || size == 8) {
                        return false;
                    }
                    movie.resize((size_t) size - 8);
                    if (!in.read(movie.data(), size - 8) || !setLyricsAtom(movie, lyrics)) {
                        return false;
                    }
                    if (remaining > 0) {
                        // Preserve media offsets when the original moov precedes mdat.
                        out.write(header, 4);
                        out.write("free", 4);
                        out.seekp(size - 8, std::ios::cur);
                    }
                } else {
                    out.write(header, 8);
                    if (!copyBytes(in, out, size - 8)) {
                        return false;
                    }
                }
            }
            if (movie.empty()) {
                return false;
            }
            Bytes header;
            bigEndian(header, (std::uint32_t) movie.size() + 8, 4);
            out.write(header.data(), 4);
            out.write("moov", 4);
            out.write(movie.data(), (std::streamsize) movie.size());
            return (bool) out;
        }
    }

    bool write(const std::filesystem::path& source, const std::filesystem::path& target, const Info& info) {
        std::ifstream in(source, std::ios::binary);
        if (!in) {
            return false;
        }
        char magic[4] = {};
        in.read(magic, 4);
        if (in.gcount() != 4) {
            return false;
        }
        bool isFlac = magic[0] == 'f' && magic[1] == 'L' && magic[2] == 'a' && magic[3] == 'C';
        bool isMp3 = (magic[0] == 'I' && magic[1] == 'D' && magic[2] == '3') ||
                ((unsigned char) magic[0] == 0xFF && ((unsigned char) magic[1] & 0xE0) == 0xE0);
        bool isM4a = !isFlac && !isMp3 && !info.lyrics.empty() && in.read(magic, 4) &&
                std::string_view(magic, 4) == "ftyp";
        if (!isFlac && !isMp3 && !isM4a) {
            return false;
        }
        bool ok = false;
        {
            std::ofstream out(target, std::ios::binary | std::ios::trunc);
            if (!out) {
                return false;
            }
            if (isM4a) {
                ok = m4a(in, out, info.lyrics);
            } else {
                ok = isFlac ? flac(in, out, info) : mp3(in, out, info);
            }
            out.flush();
            ok = ok && (bool) out;
        }
        if (!ok) {
            std::error_code error;
            std::filesystem::remove(target, error);
        }
        return ok;
    }
}
