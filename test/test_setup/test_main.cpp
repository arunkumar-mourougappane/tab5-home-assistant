// What the setup page may send: every check, every refusal code, and bodies that are not what they should be.
#include <unity.h>

#include <cstdio>
#include <set>

#include "setup_api.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

static const std::string kToken = "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.placeholder.not-a-real-token";

#define R(x) ((int)Reject::x)

void test_wifi_rules() {
  TEST_ASSERT_EQUAL(R(None), (int)validate_wifi("Home-WiFi", "correct horse"));
  TEST_ASSERT_EQUAL(R(None), (int)validate_wifi("Open-Net", ""));   // an open network
  TEST_ASSERT_EQUAL(R(SsidEmpty), (int)validate_wifi("", "correct horse"));
  TEST_ASSERT_EQUAL(R(None), (int)validate_wifi(std::string(32, 'a'), "12345678"));
  TEST_ASSERT_EQUAL(R(SsidTooLong), (int)validate_wifi(std::string(33, 'a'), "12345678"));
  TEST_ASSERT_EQUAL(R(None), (int)validate_wifi("Caf\xC3\xA9", "12345678"));   // a name may be UTF-8
  TEST_ASSERT_EQUAL(R(SsidBadChars), (int)validate_wifi("bad\nname", "12345678"));
  TEST_ASSERT_EQUAL(R(SsidBadChars), (int)validate_wifi(std::string("a\0b", 3), "12345678"));
  TEST_ASSERT_EQUAL(R(PassTooShort), (int)validate_wifi("Net", "1234567"));
  TEST_ASSERT_EQUAL(R(None), (int)validate_wifi("Net", std::string(63, 'p')));
  TEST_ASSERT_EQUAL(R(PassTooLong), (int)validate_wifi("Net", std::string(64, 'p')));
  TEST_ASSERT_EQUAL(R(PassBadChars), (int)validate_wifi("Net", "passw\xC3\xA9rd1"));
  TEST_ASSERT_EQUAL(R(PassBadChars), (int)validate_wifi("Net", "tab\tinside1"));
}

void test_ha_address_rules() {
  std::string t = kToken;
  HaUrl u;
  TEST_ASSERT_EQUAL(R(None), (int)validate_ha("http://homeassistant.local:8123", t, &u));
  TEST_ASSERT_EQUAL_STRING("homeassistant.local", u.host.c_str());
  TEST_ASSERT_EQUAL_UINT16(8123, u.port);
  TEST_ASSERT_EQUAL(R(None), (int)validate_ha("  192.168.1.20 ", t, &u));   // no scheme, spaces around
  TEST_ASSERT_EQUAL_UINT16(8123, u.port);
  TEST_ASSERT_EQUAL(R(UrlHttps), (int)validate_ha("https://ha.example.org", t));
  TEST_ASSERT_EQUAL(R(UrlHttps), (int)validate_ha("wss://ha.example.org", t));
  TEST_ASSERT_EQUAL(R(UrlInvalid), (int)validate_ha("", t));
  TEST_ASSERT_EQUAL(R(UrlInvalid), (int)validate_ha("ftp://ha.local", t));
  TEST_ASSERT_EQUAL(R(UrlInvalid), (int)validate_ha("http://ha.local:99999", t));
  TEST_ASSERT_EQUAL(R(UrlInvalid), (int)validate_ha("ha local", t));
}

void test_token_rules() {
  const char* url = "http://ha.local:8123";
  std::string t = std::string(20, 'x');
  TEST_ASSERT_EQUAL(R(None), (int)validate_ha(url, t));
  t = std::string(19, 'x');
  TEST_ASSERT_EQUAL(R(TokenTooShort), (int)validate_ha(url, t));
  t = "";
  TEST_ASSERT_EQUAL(R(TokenEmpty), (int)validate_ha(url, t));
  t = "  \r\n ";
  TEST_ASSERT_EQUAL(R(TokenEmpty), (int)validate_ha(url, t));
  t = std::string(2048, 'x');
  TEST_ASSERT_EQUAL(R(None), (int)validate_ha(url, t));
  t = std::string(2049, 'x');
  TEST_ASSERT_EQUAL(R(TokenTooLong), (int)validate_ha(url, t));
  t = std::string("abcdefghij klmnopqrstuvw");
  TEST_ASSERT_EQUAL(R(TokenBadChars), (int)validate_ha(url, t));   // a space inside
  t = std::string("abcdefghij\nklmnopqrstuvw");
  TEST_ASSERT_EQUAL(R(TokenBadChars), (int)validate_ha(url, t));   // a line break inside
  t = std::string("abcdefghij\xC3\xA9klmnopqrstuvw");
  TEST_ASSERT_EQUAL(R(TokenBadChars), (int)validate_ha(url, t));
}

void test_a_pasted_token_loses_its_surrounding_whitespace() {
  std::string t = "\n  " + kToken + " \r\n";
  TEST_ASSERT_EQUAL(R(None), (int)validate_ha("http://ha.local", t));
  TEST_ASSERT_EQUAL_STRING(kToken.c_str(), t.c_str());
}

void test_selection_rules() {
  const std::vector<std::string> offered = {"light.a", "light.b", "scene.c"};
  TEST_ASSERT_EQUAL(R(SelectionEmpty), (int)validate_selection({}, offered));
  TEST_ASSERT_EQUAL(R(None), (int)validate_selection({"light.a", "scene.c"}, offered));
  TEST_ASSERT_EQUAL(R(None), (int)validate_selection({"light.a", "light.a"}, offered));   // twice is harmless
  TEST_ASSERT_EQUAL(R(SelectionUnknown), (int)validate_selection({"light.a", "light.z"}, offered));
  TEST_ASSERT_EQUAL(R(SelectionUnknown), (int)validate_selection({"light.a"}, {}));
}

void test_wifi_and_ha_request_bodies() {
  std::string ssid, pass, url, token;
  TEST_ASSERT_EQUAL(R(None), (int)parse_wifi_request("{\"ssid\":\"Home\",\"pass\":\"12345678\"}", ssid, pass));
  TEST_ASSERT_EQUAL_STRING("Home", ssid.c_str());
  TEST_ASSERT_EQUAL(R(None), (int)parse_wifi_request("{\"ssid\":\"Open\"}", ssid, pass));   // no pass: open network
  TEST_ASSERT_EQUAL(R(None), (int)parse_wifi_request("{\"ssid\":\"Open\",\"pass\":null}", ssid, pass));
  TEST_ASSERT_EQUAL(R(BadJson), (int)parse_wifi_request("{\"ssid\":5}", ssid, pass));
  TEST_ASSERT_EQUAL(R(BadJson), (int)parse_wifi_request("{\"ssid\":\"x\",\"pass\":7}", ssid, pass));
  TEST_ASSERT_EQUAL(R(BadJson), (int)parse_wifi_request("{}", ssid, pass));
  TEST_ASSERT_EQUAL(R(SsidEmpty), (int)parse_wifi_request("{\"ssid\":\"\"}", ssid, pass));
  const std::string body = "{\"url\":\"http://ha.local:8123\",\"token\":\"" + kToken + "\\n\"}";
  TEST_ASSERT_EQUAL(R(None), (int)parse_ha_request(body.c_str(), url, token));
  TEST_ASSERT_EQUAL_STRING(kToken.c_str(), token.c_str());
  TEST_ASSERT_EQUAL(R(BadJson), (int)parse_ha_request("{\"url\":\"http://ha.local\"}", url, token));
}

static const std::vector<std::string> kOffered = {"light.a", "light.b", "scene.c"};

static std::string commit_body(const char* extra = "", const char* selection = "[\"light.a\",\"scene.c\"]") {
  return std::string("{\"wifi\":{\"ssid\":\"Home\",\"pass\":\"12345678\"},\"ha\":{\"url\":\"http://ha.local:8123\",\"token\":\"") + kToken +
         "\"},\"selection\":" + selection + extra + "}";
}

void test_a_good_commit_and_its_defaults() {
  CommitRequest c;
  TEST_ASSERT_EQUAL(R(None), (int)parse_commit(commit_body().c_str(), kOffered, c));
  TEST_ASSERT_EQUAL_STRING("home", c.start.c_str());
  TEST_ASSERT_EQUAL(300, c.dim_after_s);
  TEST_ASSERT_EQUAL_UINT32(0, c.base_generation);
  TEST_ASSERT_EQUAL(2, (int)c.selection.size());
  TEST_ASSERT_EQUAL(R(None), (int)parse_commit(commit_body(",\"name\":\"Hallway panel\",\"start\":\"clock\",\"dim_after_s\":0,\"base_generation\":29").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL_STRING("Hallway panel", c.name.c_str());
  TEST_ASSERT_EQUAL_STRING("clock", c.start.c_str());
  TEST_ASSERT_EQUAL(0, c.dim_after_s);
  TEST_ASSERT_EQUAL_UINT32(29, c.base_generation);
}

void test_commit_refusals() {
  CommitRequest c;
  TEST_ASSERT_EQUAL(R(SelectionUnknown), (int)parse_commit(commit_body("", "[\"light.a\",\"light.nope\"]").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL(R(SelectionEmpty), (int)parse_commit(commit_body("", "[]").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL(R(BadJson), (int)parse_commit(commit_body("", "[1,2]").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL(R(BadJson), (int)parse_commit(commit_body("", "\"light.a\"").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL(R(StartInvalid), (int)parse_commit(commit_body(",\"start\":\"rooms\"").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL(R(DimInvalid), (int)parse_commit(commit_body(",\"dim_after_s\":29").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL(R(None), (int)parse_commit(commit_body(",\"dim_after_s\":30").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL(R(None), (int)parse_commit(commit_body(",\"dim_after_s\":3600").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL(R(DimInvalid), (int)parse_commit(commit_body(",\"dim_after_s\":3601").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL(R(NameTooLong), (int)parse_commit(commit_body((",\"name\":\"" + std::string(41, 'n') + "\"").c_str()).c_str(), kOffered, c));
  const std::string no_wifi = "{\"ha\":{\"url\":\"http://ha.local\",\"token\":\"" + kToken + "\"},\"selection\":[\"light.a\"]}";
  TEST_ASSERT_EQUAL(R(BadJson), (int)parse_commit(no_wifi.c_str(), kOffered, c));
  const std::string https = "{\"wifi\":{\"ssid\":\"Home\"},\"ha\":{\"url\":\"https://ha.example.org\",\"token\":\"" + kToken + "\"},\"selection\":[\"light.a\"]}";
  TEST_ASSERT_EQUAL(R(UrlHttps), (int)parse_commit(https.c_str(), kOffered, c));
}

void test_a_refused_commit_leaves_the_output_untouched() {
  CommitRequest c;
  c.ssid = "keep me";
  TEST_ASSERT_EQUAL(R(SelectionUnknown), (int)parse_commit(commit_body("", "[\"nope\"]").c_str(), kOffered, c));
  TEST_ASSERT_EQUAL_STRING("keep me", c.ssid.c_str());
}

void test_the_commit_token_comes_back_trimmed() {
  const std::string body = "{\"wifi\":{\"ssid\":\"Home\"},\"ha\":{\"url\":\"http://ha.local\",\"token\":\"  " + kToken +
                           "\\r\\n\"},\"selection\":[\"light.a\"]}";
  CommitRequest c;
  TEST_ASSERT_EQUAL(R(None), (int)parse_commit(body.c_str(), kOffered, c));
  TEST_ASSERT_EQUAL_STRING(kToken.c_str(), c.token.c_str());
  TEST_ASSERT_EQUAL_STRING("", c.pass.c_str());
}

void test_garbage_bodies_are_refused_not_crashed_on() {
  std::string a, b;
  CommitRequest c;
  const char* bad[] = {"", "{", "}", "null", "[]", "\"x\"", "123", "{\"ssid\":", "{\"wifi\":null}", "\xff\xfe", "{\"a\":{\"a\":{\"a\":{\"a\":{}}}}}"};
  for (const char* s : bad) {
    TEST_ASSERT_TRUE(parse_wifi_request(s, a, b) != Reject::None);
    TEST_ASSERT_TRUE(parse_ha_request(s, a, b) != Reject::None);
    TEST_ASSERT_TRUE(parse_commit(s, kOffered, c) != Reject::None);
  }
  TEST_ASSERT_TRUE(parse_wifi_request(nullptr, a, b) != Reject::None);
  TEST_ASSERT_TRUE(parse_commit(nullptr, kOffered, c) != Reject::None);
  const std::string huge(200000, '[');
  TEST_ASSERT_TRUE(parse_commit(huge.c_str(), kOffered, c) != Reject::None);   // deeply nested
}

void test_every_refusal_has_its_own_code_and_a_json_body() {
  std::set<std::string> seen;
  for (int i = (int)Reject::None; i <= (int)Reject::DimInvalid; i++) {
    const char* code = reject_code((Reject)i);
    TEST_ASSERT_TRUE(*code != 0);
    TEST_ASSERT_TRUE(std::string(code) != "unknown");
    TEST_ASSERT_TRUE(seen.insert(code).second);
  }
  TEST_ASSERT_EQUAL_STRING("{\"error\":\"bad_url\"}", error_body(Reject::UrlInvalid).c_str());
}

// The page has a wording table keyed by the codes the panel sends. A code with no entry showed "Something went wrong" on a phone.
void test_every_code_the_page_can_receive_has_wording_in_the_page() {
  FILE* f = fopen("assets/web/setup.html", "rb");
  TEST_ASSERT_NOT_NULL_MESSAGE(f, "run the tests from the project root");
  std::string page;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) page.append(buf, n);
  fclose(f);
  // The ones a wifi, ha/test or commit body can be refused with (not the selection, name, start and dim codes: the page sends those only in M3c).
  for (Reject r : {Reject::SsidEmpty, Reject::SsidTooLong, Reject::SsidBadChars, Reject::PassTooShort, Reject::PassTooLong, Reject::PassBadChars,
                   Reject::UrlInvalid, Reject::UrlHttps, Reject::TokenEmpty, Reject::TokenTooShort, Reject::TokenTooLong, Reject::TokenBadChars}) {
    const std::string key = std::string("\n ") + reject_code(r) + ":[";
    TEST_ASSERT_TRUE_MESSAGE(page.find(key) != std::string::npos, reject_code(r));
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_wifi_rules);
  RUN_TEST(test_ha_address_rules);
  RUN_TEST(test_token_rules);
  RUN_TEST(test_a_pasted_token_loses_its_surrounding_whitespace);
  RUN_TEST(test_selection_rules);
  RUN_TEST(test_wifi_and_ha_request_bodies);
  RUN_TEST(test_a_good_commit_and_its_defaults);
  RUN_TEST(test_commit_refusals);
  RUN_TEST(test_a_refused_commit_leaves_the_output_untouched);
  RUN_TEST(test_the_commit_token_comes_back_trimmed);
  RUN_TEST(test_garbage_bodies_are_refused_not_crashed_on);
  RUN_TEST(test_every_refusal_has_its_own_code_and_a_json_body);
  RUN_TEST(test_every_code_the_page_can_receive_has_wording_in_the_page);
  return UNITY_END();
}
