#include "yam/id3.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace yam {

namespace {

void writeSynchsafe(std::vector<unsigned char>& out, uint32_t value, int bytes) {
    for (int i = bytes - 1; i >= 0; --i)
        out.push_back(static_cast<unsigned char>((value >> (7 * i)) & 0x7F));
}

void pushBytes(std::vector<unsigned char>& out, const void* data, size_t n) {
    const auto* p = static_cast<const unsigned char*>(data);
    out.insert(out.end(), p, p + n);
}

void pushAscii(std::vector<unsigned char>& out, const char* s) {
    pushBytes(out, s, std::strlen(s));
}

// Appends a text frame (ID3v2.3) with UTF-16 content. The 4-byte frame id and
// big-endian size header are written, followed by two zero flag bytes.
void addTextFrame(std::vector<unsigned char>& out, const char id[4], const std::string& text) {
    if (text.empty()) return;
    std::vector<unsigned char> payload;
    payload.push_back(0x01); // encoding: UTF-16 with BOM
    payload.push_back(0xFF);
    payload.push_back(0xFE);
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        payload.push_back(c == 0 ? 0x20 : c);
        payload.push_back(0x00);
    }
    pushAscii(out, id);
    uint32_t sz = static_cast<uint32_t>(payload.size());
    out.push_back(static_cast<unsigned char>((sz >> 24) & 0xFF));
    out.push_back(static_cast<unsigned char>((sz >> 16) & 0xFF));
    out.push_back(static_cast<unsigned char>((sz >> 8) & 0xFF));
    out.push_back(static_cast<unsigned char>(sz & 0xFF));
    out.push_back(0);
    out.push_back(0); // no frame flags
    out.insert(out.end(), payload.begin(), payload.end());
}

void addCommentFrame(std::vector<unsigned char>& out, const std::string& text) {
    if (text.empty()) return;
    std::vector<unsigned char> payload;
    payload.push_back(0x01); // encoding: UTF-16
    payload.push_back(0x00);
    payload.push_back(0x00);
    payload.push_back(0x00); // language "eng"
    payload.push_back(0xFF);
    payload.push_back(0xFE);
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        payload.push_back(c == 0 ? 0x20 : c);
        payload.push_back(0x00);
    }
    pushAscii(out, "COMM");
    uint32_t sz = static_cast<uint32_t>(payload.size());
    out.push_back(static_cast<unsigned char>((sz >> 24) & 0xFF));
    out.push_back(static_cast<unsigned char>((sz >> 16) & 0xFF));
    out.push_back(static_cast<unsigned char>((sz >> 8) & 0xFF));
    out.push_back(static_cast<unsigned char>(sz & 0xFF));
    out.push_back(0);
    out.push_back(0);
    out.insert(out.end(), payload.begin(), payload.end());
}

void addCoverFrame(std::vector<unsigned char>& out, const std::vector<unsigned char>& cover, const char* mime) {
    if (cover.empty()) return;
    std::vector<unsigned char> payload;
    payload.push_back(0x00); // encoding: Latin-1 in the APIC frame
    const char* m = (std::strstr(mime, "png")) ? "image/png" : "image/jpeg";
    pushAscii(payload, m);
    payload.push_back(0x00); // null-terminate mime
    payload.push_back(0x03); // picture type: front cover
    payload.push_back(0x00); // empty description
    payload.insert(payload.end(), cover.begin(), cover.end());
    pushAscii(out, "APIC");
    uint32_t sz = static_cast<uint32_t>(payload.size());
    out.push_back(static_cast<unsigned char>((sz >> 24) & 0xFF));
    out.push_back(static_cast<unsigned char>((sz >> 16) & 0xFF));
    out.push_back(static_cast<unsigned char>((sz >> 8) & 0xFF));
    out.push_back(static_cast<unsigned char>(sz & 0xFF));
    out.push_back(0);
    out.push_back(0);
    out.insert(out.end(), payload.begin(), payload.end());
}

bool readFile(const std::string& path, std::vector<unsigned char>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    std::streamoff len = f.tellg();
    if (len < 0) return false;
    f.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(len));
    if (len > 0) f.read(reinterpret_cast<char*>(out.data()), len);
    return f.good() || f.eof();
}

// Removes a leading ID3v2 tag (header + body, plus optional footer) from audio.
std::vector<unsigned char> stripId3(const std::vector<unsigned char>& data) {
    if (data.size() >= 10 && data[0] == 'I' && data[1] == 'D' && data[2] == '3') {
        size_t size = ((static_cast<size_t>(data[6]) & 0x7F) << 21) | ((static_cast<size_t>(data[7]) & 0x7F) << 14) |
                      ((static_cast<size_t>(data[8]) & 0x7F) << 7) | (static_cast<size_t>(data[9]) & 0x7F);
        size_t total = 10 + size;
        if (total <= data.size()) {
            bool footer = (data[5] & 0x10) != 0;
            if (footer && total + 10 <= data.size()) total += 10;
            return std::vector<unsigned char>(data.begin() + static_cast<std::ptrdiff_t>(total), data.end());
        }
    }
    return data;
}

} // namespace

bool writeId3Tags(const std::string& mp3Path, const TrackTags& tags, std::string* error) {
    std::vector<unsigned char> audio;
    if (!readFile(mp3Path, audio)) {
        if (error) *error = "cannot read mp3 file";
        return false;
    }
    audio = stripId3(audio);

    std::vector<unsigned char> header;
    header.push_back('I');
    header.push_back('D');
    header.push_back('3');
    header.push_back(0x03); // version 2.3.0
    header.push_back(0x00); // revision
    header.push_back(0x00); // flags: none

    std::vector<unsigned char> frames;
    addTextFrame(frames, "TIT2", tags.title);
    addTextFrame(frames, "TPE1", tags.artist);
    addTextFrame(frames, "TPE2", tags.albumArtist);
    addTextFrame(frames, "TALB", tags.album);
    addTextFrame(frames, "TYER", tags.year);
    addTextFrame(frames, "TRCK", tags.track);
    addTextFrame(frames, "TCON", tags.genre);
    addCommentFrame(frames, tags.comment);
    if (!tags.cover.empty()) {
        const char* mime = "image/jpeg";
        if (tags.cover.size() >= 8 && tags.cover[0] == 0x89 && tags.cover[1] == 'P' && tags.cover[2] == 'N' &&
            tags.cover[3] == 'G')
            mime = "image/png";
        addCoverFrame(frames, tags.cover, mime);
    }

    if (frames.size() > 0xFFFFFFF0) {
        if (error) *error = "tag too large";
        return false;
    }
    writeSynchsafe(header, static_cast<uint32_t>(frames.size()), 4);

    std::vector<unsigned char> output;
    output.reserve(header.size() + frames.size() + audio.size() + 128);
    output.insert(output.end(), header.begin(), header.end());
    output.insert(output.end(), frames.begin(), frames.end());
    output.insert(output.end(), audio.begin(), audio.end());

    std::ofstream f(mp3Path, std::ios::binary | std::ios::trunc);
    if (!f) {
        if (error) *error = "cannot write mp3 file";
        return false;
    }
    f.write(reinterpret_cast<const char*>(output.data()), static_cast<std::streamsize>(output.size()));
    f.flush();
    if (!f.good()) {
        if (error) *error = "write failed";
        return false;
    }
    return true;
}

} // namespace yam