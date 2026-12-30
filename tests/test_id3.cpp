#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "yam/id3.hpp"

static int failures = 0;
#define CHECK(cond, msg)                                                  \
    do {                                                                  \
        if (!(cond)) {                                                    \
            std::fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); \
            ++failures;                                                   \
        }                                                                 \
    } while (0)

int main() {
    const std::string path = "/tmp/gigatool/id3_test.mp3";
    // A minimal fake MP3: 10 bytes of "audio", with no leading tag.
    {
        FILE* f = std::fopen(path.c_str(), "wb");
        fwrite("AUDIODATA01", 1, 11, f);
        std::fclose(f);
    }

    yam::TrackTags tags;
    tags.title = "Song Title";
    tags.artist = "Artist One, Artist Two";
    tags.albumArtist = "Artist One";
    tags.album = "My Album";
    tags.year = "2019";
    tags.track = "3/12";
    tags.genre = "Electronic";
    tags.comment = "Exported by YaMusicC++";
    // Fake JPEG header bytes.
    tags.cover.assign({0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0, 1});

    std::string error;
    CHECK(yam::writeId3Tags(path, tags, &error), "writeId3Tags should succeed");
    if (!failures && !error.empty()) std::fprintf(stderr, "note: error=%s\n", error.c_str());

    // Read back and validate the structure.
    FILE* f = std::fopen(path.c_str(), "rb");
    CHECK(f != nullptr, "file should reopen");
    if (f) {
        unsigned char hdr[10];
        CHECK(std::fread(hdr, 1, 10, f) == 10, "read header");
        CHECK(hdr[0] == 'I' && hdr[1] == 'D' && hdr[2] == '3', "ID3 signature");
        CHECK(hdr[3] == 0x03, "version 2.3");
        size_t tagSize = ((size_t)(hdr[6] & 0x7F) << 21) | ((size_t)(hdr[7] & 0x7F) << 14) |
                         ((size_t)(hdr[8] & 0x7F) << 7) | ((size_t)(hdr[9] & 0x7F));
        CHECK(tagSize > 20, "tag body non-empty");
        std::vector<unsigned char> body(tagSize);
        CHECK(std::fread(body.data(), 1, tagSize, f) == tagSize, "read full tag body");
        // Audio must follow immediately with original bytes preserved.
        unsigned char tail[11] = {0};
        CHECK(std::fread(tail, 1, 11, f) == 11, "read audio tail");
        CHECK(std::memcmp(tail, "AUDIODATA01", 11) == 0, "audio frames preserved");
        // Frame presence checks: 4-byte ids in body.
        std::string s(body.begin(), body.end());
        CHECK(s.find("TIT2") != std::string::npos, "TIT2 present");
        CHECK(s.find("TPE1") != std::string::npos, "TPE1 present");
        CHECK(s.find("TALB") != std::string::npos, "TALB present");
        CHECK(s.find("APIC") != std::string::npos, "APIC present");
        CHECK(s.find("image/jpeg") != std::string::npos, "jpeg mime present");
        CHECK(s.find("This is not present xyz") == std::string::npos, "no garbage");
        std::fclose(f);
    }

    // Re-writing on top should replace the tag, not duplicate it.
    {
        std::string e2;
        yam::TrackTags t2 = tags;
        t2.album = "Second Album";
        CHECK(yam::writeId3Tags(path, t2, &e2), "rewrite should succeed");
        FILE* g = std::fopen(path.c_str(), "rb");
        unsigned char hh[10];
        CHECK(std::fread(hh, 1, 10, g) == 10, "read rewrite header");
        size_t sz = ((size_t)(hh[6] & 0x7F) << 21) | ((size_t)(hh[7] & 0x7F) << 14) |
                    ((size_t)(hh[8] & 0x7F) << 7) | ((size_t)(hh[9] & 0x7F));
        std::vector<unsigned char> body2(sz);
        CHECK(std::fread(body2.data(), 1, sz, g) == sz, "read rewrite body");
        std::string s2(body2.begin(), body2.end());
        size_t talb = s2.find(std::string("TALB"));
        CHECK(talb != std::string::npos, "TALB present after rewrite");
        unsigned char tail2[11] = {0};
        CHECK(std::fread(tail2, 1, 11, g) == 11, "read audio after rewrite");
        CHECK(std::memcmp(tail2, "AUDIODATA01", 11) == 0, "audio preserved after rewrite");
        std::fclose(g);
    }

    if (failures == 0) {
        std::printf("ALL ID3 TESTS PASSED\n");
        return 0;
    }
    std::printf("%d FAILURES\n", failures);
    return 1;
}