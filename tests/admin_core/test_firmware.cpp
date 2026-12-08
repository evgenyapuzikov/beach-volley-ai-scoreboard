// SPDX-License-Identifier: MIT
#include "admin_core/firmware.hpp"

#include <gtest/gtest.h>

#include <algorithm>

#include "admin_core/fake_updater.hpp"

using beachref::admin::AppImageInfo;
using beachref::admin::FirmwareUpload;
using beachref::admin::kAppImageHeaderBytes;
using beachref::admin::parse_app_image;
using beachref::admin::testing::FakeUpdater;
using beachref::admin::testing::make_image;
using Result = FirmwareUpload::Result;

namespace {

const uint8_t* bytes(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

}  // namespace

TEST(AppImage, ReadsTheAppDescription) {
  const std::string img = make_image(1000);
  AppImageInfo info;
  std::string why;
  ASSERT_TRUE(parse_app_image(bytes(img), img.size(), &info, &why)) << why;
  EXPECT_EQ(info.project, "beachref");
  EXPECT_EQ(info.version, "v1.2-3-gabc");
  EXPECT_EQ(info.date, "Dec  8 2026");
  EXPECT_EQ(info.time, "12:34:56");
  EXPECT_EQ(info.idf, "v6.1.1");
  EXPECT_EQ(info.chip_id, 9);
}

TEST(AppImage, RejectsWhatIsNotAnApp) {
  AppImageInfo info;
  std::string why;
  std::string img = make_image(1000);
  EXPECT_FALSE(parse_app_image(bytes(img), kAppImageHeaderBytes - 1, &info, &why));

  img[0] = 0x7F;  // an ELF file
  EXPECT_FALSE(parse_app_image(bytes(img), img.size(), &info, &why));
  EXPECT_NE(why.find("not a firmware image"), std::string::npos);

  img = make_image(1000);
  img[32] = 0;  // no app description (a bootloader, say)
  EXPECT_FALSE(parse_app_image(bytes(img), img.size(), &info, &why));

  img = make_image(1000);
  img[32 + 48] = '\x01';  // garbage in the project name
  EXPECT_FALSE(parse_app_image(bytes(img), img.size(), &info, &why));
}

TEST(FirmwareUpload, PassesEveryByteOnInChunks) {
  FakeUpdater u;
  const std::string img = make_image(3000);
  FirmwareUpload up(&u);
  ASSERT_EQ(up.begin(img.size()), Result::Ok);
  for (std::size_t off = 0; off < img.size(); off += 100) {  // header arrives in several pieces
    ASSERT_EQ(up.feed(bytes(img) + off, std::min<std::size_t>(100, img.size() - off)), Result::Ok);
    EXPECT_EQ(u.began, off + 100 >= kAppImageHeaderBytes) << "flash untouched until the header is checked";
  }
  ASSERT_EQ(up.finish(), Result::Ok);
  EXPECT_EQ(u.written, img);
  EXPECT_TRUE(u.finished);
  EXPECT_FALSE(u.aborted);
  EXPECT_EQ(up.info().version, "v1.2-3-gabc");
}

TEST(FirmwareUpload, RefusesAnotherProjectOrChipBeforeWriting) {
  for (const std::string& img : {make_image(1000, "hello_world"), make_image(1000, "beachref", 0 /* ESP32 */)}) {
    FakeUpdater u;
    FirmwareUpload up(&u);
    ASSERT_EQ(up.begin(img.size()), Result::Ok);
    EXPECT_EQ(up.feed(bytes(img), img.size()), Result::BadImage);
    EXPECT_FALSE(u.began);
    EXPECT_TRUE(u.written.empty());
    EXPECT_EQ(up.finish(), Result::BadImage) << "stays failed";
    EXPECT_EQ(FirmwareUpload::http_status(Result::BadImage), 400);
  }
}

TEST(FirmwareUpload, TooLargeOrTooSmall) {
  FakeUpdater u;
  u.max_size = 2000;
  FirmwareUpload big(&u);
  EXPECT_EQ(big.begin(2001), Result::TooLarge);
  EXPECT_NE(big.error().find("2000"), std::string::npos);
  EXPECT_EQ(FirmwareUpload::http_status(Result::TooLarge), 413);
  FirmwareUpload small(&u);
  EXPECT_EQ(small.begin(100), Result::BadImage);
}

TEST(FirmwareUpload, TruncatedOrOverlongUploadIsDropped) {
  const std::string img = make_image(2000);
  {
    FakeUpdater u;
    FirmwareUpload up(&u);
    ASSERT_EQ(up.begin(img.size()), Result::Ok);
    ASSERT_EQ(up.feed(bytes(img), 1500), Result::Ok);
    EXPECT_EQ(up.finish(), Result::BadImage);
    EXPECT_TRUE(u.aborted);
    EXPECT_FALSE(u.finished);
  }
  {
    FakeUpdater u;
    FirmwareUpload up(&u);
    ASSERT_EQ(up.begin(1000), Result::Ok);
    EXPECT_EQ(up.feed(bytes(img), img.size()), Result::BadImage);
  }
}

TEST(FirmwareUpload, ConnectionLostAbortsInTheDestructor) {
  FakeUpdater u;
  const std::string img = make_image(2000);
  {
    FirmwareUpload up(&u);
    ASSERT_EQ(up.begin(img.size()), Result::Ok);
    ASSERT_EQ(up.feed(bytes(img), 1000), Result::Ok);
  }
  EXPECT_TRUE(u.began);
  EXPECT_TRUE(u.aborted);
}

TEST(FirmwareUpload, FlashErrorsAndFailedVerification) {
  const std::string img = make_image(2000);
  {
    FakeUpdater u;
    u.fail_write = true;
    FirmwareUpload up(&u);
    ASSERT_EQ(up.begin(img.size()), Result::Ok);
    EXPECT_EQ(up.feed(bytes(img), img.size()), Result::FlashError);
    EXPECT_EQ(up.error(), "flash write failed");
    EXPECT_TRUE(u.aborted);
    EXPECT_EQ(FirmwareUpload::http_status(Result::FlashError), 500);
  }
  {
    FakeUpdater u;
    u.fail_finish = true;
    FirmwareUpload up(&u);
    ASSERT_EQ(up.begin(img.size()), Result::Ok);
    ASSERT_EQ(up.feed(bytes(img), img.size()), Result::Ok);
    EXPECT_EQ(up.finish(), Result::BadImage);
    EXPECT_EQ(up.error(), "image checksum is wrong");
    EXPECT_FALSE(u.aborted) << "a failed finish already released the slot";
  }
}
