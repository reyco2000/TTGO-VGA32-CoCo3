// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_jvc/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: JVC disk image geometry and headers.
// ============================================================================
#include <unity.h>
#include <vector>
#include <cstring>
#include "emu/jvc.h"

using namespace emu;

struct MemBackend : DiskBackend {
  std::vector<uint8_t> d;
  bool ro = false, failRead = false, failWrite = false;
  uint32_t reportSize = 0xFFFFFFFFu;  // override size() when not max
  uint32_t size() const override { return reportSize != 0xFFFFFFFFu ? reportSize : (uint32_t)d.size(); }
  bool readAt(uint32_t off, uint8_t* b, uint32_t n) override {
    if (failRead || (uint64_t)off + n > d.size()) return false;
    memcpy(b, &d[off], n); return true;
  }
  bool writeAt(uint32_t off, const uint8_t* b, uint32_t n) override {
    if (failWrite || (uint64_t)off + n > d.size()) return false;
    memcpy(&d[off], b, n); return true;
  }
  bool readOnly() const override { return ro; }
};

static MemBackend mb;
void setUp() { mb = MemBackend(); }
void tearDown() {}

static void fillPattern() { for (size_t i = 0; i < mb.d.size(); i++) mb.d[i] = (uint8_t)(i * 7 + (i >> 8)); }

void test_plain_35_track_ss() {
  JvcGeometry g;
  TEST_ASSERT_EQUAL(JvcError::Ok, jvcParse(161280, nullptr, g));
  TEST_ASSERT_EQUAL_UINT8(35, g.tracks); TEST_ASSERT_EQUAL_UINT8(1, g.sides);
  TEST_ASSERT_EQUAL_UINT8(18, g.sectorsPerTrack); TEST_ASSERT_EQUAL_UINT8(0, g.headerSize);
  TEST_ASSERT_EQUAL_UINT8(1, g.firstSector); TEST_ASSERT_EQUAL_UINT16(256, g.sectorSize);
}
void test_40_track_ds() {
  JvcGeometry g;
  uint8_t h[2] = {18, 2};
  TEST_ASSERT_EQUAL(JvcError::Ok, jvcParse(2 + 40 * 2 * 18 * 256, h, g));
  TEST_ASSERT_EQUAL_UINT8(40, g.tracks); TEST_ASSERT_EQUAL_UINT8(2, g.sides);
}
void test_header_2_bytes_sides() {
  JvcGeometry g;
  uint8_t h[2] = {18, 2};
  TEST_ASSERT_EQUAL(JvcError::Ok, jvcParse(2 + 35 * 2 * 18 * 256, h, g));
  TEST_ASSERT_EQUAL_UINT8(2, g.headerSize); TEST_ASSERT_EQUAL_UINT8(2, g.sides);
  TEST_ASSERT_EQUAL_UINT8(35, g.tracks);
}
void test_header_4_first_sector() {
  JvcGeometry g;
  uint8_t h[4] = {10, 1, 1, 0};
  TEST_ASSERT_EQUAL(JvcError::Ok, jvcParse(4 + 20 * 10 * 256, h, g));
  TEST_ASSERT_EQUAL_UINT8(0, g.firstSector); TEST_ASSERT_EQUAL_UINT8(10, g.sectorsPerTrack);
  TEST_ASSERT_EQUAL_UINT8(20, g.tracks);
}
void test_reject_zero_bytes() {
  JvcGeometry g;
  TEST_ASSERT_EQUAL(JvcError::Empty, jvcParse(0, nullptr, g));
}
void test_reject_partial_sector() {
  JvcGeometry g; uint8_t h[4] = {};
  TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(161280 + 300, h, g));  // header 44
  TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(161280 + 5, h, g));    // attribute flag
}
void test_reject_bad_size_not_multiple() {
  JvcGeometry g;
  TEST_ASSERT_EQUAL(JvcError::BadSize, jvcParse(18 * 256 * 3 + 256, nullptr, g));  // 3.05 tracks
}
void test_reject_too_large() {
  JvcGeometry g; uint8_t h[2] = {18, 2};
  TEST_ASSERT_EQUAL(JvcError::TooLarge, jvcParse(2 + 81 * 2 * 18 * 256, h, g));
  TEST_ASSERT_EQUAL(JvcError::Ok, jvcParse(2 + 80 * 2 * 18 * 256, h, g));
}
void test_reject_bad_header_fields() {
  JvcGeometry g;
  uint8_t zspt[1] = {0};     TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(1 + 4608, zspt, g));
  uint8_t zside[2] = {18, 0}; TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(2 + 4608, zside, g));
  uint8_t s3[2] = {18, 3};   TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(2 + 3 * 4608, s3, g));
  uint8_t sz0[3] = {18, 1, 0}; TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(3 + 4608, sz0, g));
  uint8_t sz2[3] = {18, 1, 2}; TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(3 + 4608, sz2, g));
  uint8_t szbig[3] = {18, 1, 200}; TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(3 + 4608, szbig, g));
  uint8_t sptbig[1] = {200}; TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(1 + 200 * 256, sptbig, g));
  uint8_t fs[4] = {18, 1, 1, 250}; TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(4 + 4608, fs, g));
  TEST_ASSERT_EQUAL(JvcError::BadHeader, jvcParse(1 + 4608, nullptr, g));
}
void test_header_only_is_empty() {
  JvcGeometry g; uint8_t h[2] = {18, 1};
  TEST_ASSERT_EQUAL(JvcError::Empty, jvcParse(2, h, g));
}
void test_read_write_roundtrip_offsets() {
  mb.d.assign(2 + 35 * 2 * 18 * 256, 0);
  mb.d[0] = 18; mb.d[1] = 2; fillPattern(); mb.d[0] = 18; mb.d[1] = 2;
  DiskImage im; TEST_ASSERT_TRUE(im.mount(&mb));
  uint8_t buf[256];
  TEST_ASSERT_TRUE(im.readSector(1, 1, 3, buf));
  uint32_t off = (((1 * 2) + 1) * 18 + 2) * 256 + 2;
  TEST_ASSERT_EQUAL_MEMORY(&mb.d[off], buf, 256);
  uint8_t w[256]; for (int i = 0; i < 256; i++) w[i] = (uint8_t)(255 - i);
  TEST_ASSERT_TRUE(im.writeSector(1, 1, 3, w));
  TEST_ASSERT_EQUAL_MEMORY(w, &mb.d[off], 256);
  TEST_ASSERT_TRUE(im.readSector(1, 1, 3, buf));
  TEST_ASSERT_EQUAL_MEMORY(w, buf, 256);
}
void test_first_sector_zero_mapping() {
  mb.d.assign(4 + 2 * 10 * 256, 0); mb.d[0] = 10; mb.d[1] = 1; mb.d[2] = 1; mb.d[3] = 0;
  DiskImage im; TEST_ASSERT_TRUE(im.mount(&mb));
  uint8_t buf[256];
  TEST_ASSERT_TRUE(im.readSector(0, 0, 0, buf));
  TEST_ASSERT_TRUE(im.readSector(1, 0, 9, buf));
  TEST_ASSERT_FALSE(im.readSector(0, 0, 10, buf));
}
void test_rnf_out_of_range() {
  mb.d.assign(35 * 18 * 256, 0);
  DiskImage im; TEST_ASSERT_TRUE(im.mount(&mb));
  uint8_t buf[256];
  TEST_ASSERT_FALSE(im.readSector(35, 0, 1, buf));   // track
  TEST_ASSERT_FALSE(im.readSector(0, 1, 1, buf));    // side on SS disk
  TEST_ASSERT_FALSE(im.readSector(0, 0, 0, buf));    // below firstSector
  TEST_ASSERT_FALSE(im.readSector(0, 0, 19, buf));   // above spt
  TEST_ASSERT_FALSE(im.readSector(0, 0, 255, buf));
  TEST_ASSERT_TRUE(im.readSector(34, 0, 18, buf));
  TEST_ASSERT_FALSE(im.readSector(0, 0, 1, nullptr));
}
void test_writes_refused_readonly() {
  mb.d.assign(35 * 18 * 256, 0x11); mb.ro = true;
  DiskImage im; TEST_ASSERT_TRUE(im.mount(&mb));
  TEST_ASSERT_TRUE(im.readOnly());
  uint8_t w[256] = {0};
  TEST_ASSERT_FALSE(im.writeSector(0, 0, 1, w));
  TEST_ASSERT_EQUAL_UINT8(0x11, mb.d[0]);
}
void test_backend_failures() {
  mb.d.assign(35 * 18 * 256, 0);
  DiskImage im; TEST_ASSERT_TRUE(im.mount(&mb));
  uint8_t buf[256] = {0};
  mb.failRead = true;  TEST_ASSERT_FALSE(im.readSector(0, 0, 1, buf));
  mb.failRead = false; mb.failWrite = true; TEST_ASSERT_FALSE(im.writeSector(0, 0, 1, buf));
  // header read failure on mount
  MemBackend h; h.d.assign(2 + 35 * 2 * 18 * 256, 0); h.d[0] = 18; h.d[1] = 2; h.failRead = true;
  DiskImage im2; TEST_ASSERT_FALSE(im2.mount(&h)); TEST_ASSERT_FALSE(im2.mounted());
}
void test_shrunk_backend_is_rnf() {
  mb.d.assign(35 * 18 * 256, 0);
  DiskImage im; TEST_ASSERT_TRUE(im.mount(&mb));
  mb.reportSize = 100 * 256;  // backend now reports less data than the geometry
  uint8_t buf[256];
  TEST_ASSERT_FALSE(im.readSector(34, 0, 18, buf));
  TEST_ASSERT_TRUE(im.readSector(0, 0, 1, buf));
}
void test_mount_rejects_and_unmount() {
  mb.d.assign(300, 0);
  DiskImage im;
  TEST_ASSERT_FALSE(im.mount(&mb)); TEST_ASSERT_FALSE(im.mounted());
  TEST_ASSERT_EQUAL(JvcError::BadHeader, im.lastError());
  uint8_t buf[256];
  TEST_ASSERT_FALSE(im.readSector(0, 0, 1, buf));  // unmounted
  TEST_ASSERT_FALSE(im.mount(nullptr));
  mb.d.assign(35 * 18 * 256, 0);
  TEST_ASSERT_TRUE(im.mount(&mb)); im.unmount();
  TEST_ASSERT_FALSE(im.mounted()); TEST_ASSERT_FALSE(im.readSector(0, 0, 1, buf));
}
void test_create_blank() {
  mb.d.assign(35 * 18 * 256, 0);
  TEST_ASSERT_TRUE(jvcCreateBlank(mb, 35, 1));
  DiskImage im; TEST_ASSERT_TRUE(im.mount(&mb));
  TEST_ASSERT_EQUAL_UINT8(35, im.geo().tracks); TEST_ASSERT_EQUAL_UINT8(0, im.geo().headerSize);
  uint8_t buf[256]; TEST_ASSERT_TRUE(im.readSector(34, 0, 18, buf));
  for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_UINT8(0xFF, buf[i]);
  // double sided round-trips as 2 sides
  MemBackend b2; b2.d.assign(2 + 40 * 2 * 18 * 256, 0);
  TEST_ASSERT_TRUE(jvcCreateBlank(b2, 40, 2));
  DiskImage i2; TEST_ASSERT_TRUE(i2.mount(&b2));
  TEST_ASSERT_EQUAL_UINT8(2, i2.geo().sides); TEST_ASSERT_EQUAL_UINT8(40, i2.geo().tracks);
  // bad args / failing / readonly
  TEST_ASSERT_FALSE(jvcCreateBlank(mb, 0, 1)); TEST_ASSERT_FALSE(jvcCreateBlank(mb, 81, 1));
  TEST_ASSERT_FALSE(jvcCreateBlank(mb, 35, 3)); TEST_ASSERT_FALSE(jvcCreateBlank(mb, 35, 0));
  mb.failWrite = true; TEST_ASSERT_FALSE(jvcCreateBlank(mb, 35, 1));
  mb.failWrite = false; mb.ro = true; TEST_ASSERT_FALSE(jvcCreateBlank(mb, 35, 1));
  MemBackend small; small.d.assign(1000, 0);  // too small: write fails
  TEST_ASSERT_FALSE(jvcCreateBlank(small, 35, 1));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_plain_35_track_ss);
  RUN_TEST(test_40_track_ds);
  RUN_TEST(test_header_2_bytes_sides);
  RUN_TEST(test_header_4_first_sector);
  RUN_TEST(test_reject_zero_bytes);
  RUN_TEST(test_reject_partial_sector);
  RUN_TEST(test_reject_bad_size_not_multiple);
  RUN_TEST(test_reject_too_large);
  RUN_TEST(test_reject_bad_header_fields);
  RUN_TEST(test_header_only_is_empty);
  RUN_TEST(test_read_write_roundtrip_offsets);
  RUN_TEST(test_first_sector_zero_mapping);
  RUN_TEST(test_rnf_out_of_range);
  RUN_TEST(test_writes_refused_readonly);
  RUN_TEST(test_backend_failures);
  RUN_TEST(test_shrunk_backend_is_rnf);
  RUN_TEST(test_mount_rejects_and_unmount);
  RUN_TEST(test_create_blank);
  return UNITY_END();
}
