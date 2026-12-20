// The bundled yyjson is the release the wrap names, with the JSON5 reader and
// the writer compiled in.
#include <yyjson.h>

#include <cstdlib>
#include <cstring>
#include <string>

#include <gtest/gtest.h>

TEST(yyjson_available, bundledReleaseIsTheOneTheWrapNames) {
  EXPECT_EQ(yyjson_version(), static_cast<uint32_t>(0x000D00));
}

TEST(yyjson_available, json5ReaderAndWriterAreCompiledIn) {
  char text[] = "{a: 1, /* comment */ 'b': [0x10,],}";
  yyjson_doc* doc =
      yyjson_read(text, std::strlen(text), YYJSON_READ_JSON5);
  EXPECT_TRUE(doc != nullptr);
  if (doc == nullptr) return;
  yyjson_val* root = yyjson_doc_get_root(doc);
  EXPECT_EQ(yyjson_get_int(yyjson_obj_get(root, "a")), 1);
  char* written = yyjson_write(doc, 0, nullptr);
  EXPECT_TRUE(written != nullptr);
  if (written != nullptr) {
    EXPECT_EQ(std::string(written), std::string("{\"a\":1,\"b\":[16]}"));
    std::free(written);
  }
  yyjson_doc_free(doc);
}
