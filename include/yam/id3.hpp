#pragma once

#include <string>
#include <vector>

namespace yam {

// Metadata to embed into an MP3 file's ID3v2 tag.
struct TrackTags {
    std::string title;       // TIT2
    std::string artist;      // TPE1 (performers, comma separated)
    std::string albumArtist; // TPE2
    std::string album;       // TALB
    std::string year;        // TYER (4-digit year string)
    std::string track;       // TRCK (e.g. "3" or "3/12")
    std::string genre;       // TCON
    std::string comment;     // COMM
    std::vector<unsigned char> cover; // JPEG/PNG bytes for APIC (front cover)
};

// Embeds an ID3v2.3 tag into an existing MP3 file. Audio frames are kept
// byte-for-byte; any existing leading ID3v2 tag is stripped first. Returns true
// on success. If `error` is non-null it receives a human-readable reason.
bool writeId3Tags(const std::string& mp3Path, const TrackTags& tags, std::string* error = nullptr);

} // namespace yam