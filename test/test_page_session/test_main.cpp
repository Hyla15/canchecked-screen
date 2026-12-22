// Native tests for the page on another network than the dashboard's own Wi-Fi
// (dashcore/page_session.h): logging in, sessions and the code of every request. The examples in
// test/fixtures/page_session.json are also what web/js/model/page_session.js is tested with.

#include <ArduinoJson.h>
#include <unity.h>

#include <string>

#include "../support/repo_file.h"
#include "../support/sha256.h"
#include "dashcore/page_session.h"

using namespace dash;
using testsupport::hmacHex;
using testsupport::sha256Hex;

void setUp() {}
void tearDown() {}

#define SAME(expected, actual) TEST_ASSERT_EQUAL_STRING(std::string(expected).c_str(), std::string(actual).c_str())
#define STATE(expected, ...) TEST_ASSERT_EQUAL(int(CodeState::expected), int(__VA_ARGS__))

const std::string kKey(64, 'a');
const std::string kId = "0123456789abcdef";
const std::string kEmpty = sha256Hex("");

// The header of a request, as the page makes it.
std::string codeOf(const RequestLine& line, uint32_t counter, const std::string& content = kEmpty,
                   const std::string& id = kId, const std::string& key = kKey) {
    return id + "." + std::to_string(counter) + "." + content + "." + requestCode(hmacHex, key, line, counter, content);
}

const RequestLine kGet = {"GET", "/api/info", ""};
const RequestLine kPut = {"PUT", "/api/profiles/file?id=a&name=signals.json", "application/octet-stream"};

void test_the_examples_that_the_page_is_tested_with() {
    JsonDocument doc;
    TEST_ASSERT_FALSE(bool(deserializeJson(doc, testsupport::readRepoFile("test/fixtures/page_session.json"))));
    PageAccess page;
    page.hash = doc["hash"].as<std::string>();
    page.devices = doc["devices"].as<std::string>();
    const std::string challenge = doc["session"]["challenge"];
    const std::string id = doc["session"]["id"];
    SAME(doc["login"]["proof"].as<std::string>(), loginProof(hmacHex, page, doc["login"]["challenge"]));
    const std::string secret = deviceSecret(hmacHex, page);
    SAME(doc["secret"].as<std::string>(), secret);
    SAME(doc["session"]["proof"].as<std::string>(), sessionProof(hmacHex, secret, challenge));
    const std::string key = sessionKey(hmacHex, secret, challenge, id);
    SAME(doc["session"]["key"].as<std::string>(), key);

    Sessions sessions;
    sessions.open(id, key);
    size_t n = 0;
    for (JsonObjectConst r : doc["requests"].as<JsonArrayConst>()) {
        const RequestLine line = {r["method"], r["uri"], r["contentType"]};
        const std::string header = r["header"];
        RequestCode code;
        STATE(Right, sessions.check(hmacHex, header, line, code));
        SAME(sha256Hex(r["content"].as<std::string>()), code.content);
        TEST_ASSERT_EQUAL_UINT32(r["counter"].as<uint32_t>(), code.counter);
        TEST_ASSERT_TRUE(header.size() <= 157);
        ++n;
        if (code.counter > 1000) {  // the highest there is: a new session for the rest
            sessions.clear();
            sessions.open(id, key);
        }
    }
    TEST_ASSERT_TRUE(n >= 5);
}

void test_a_new_password_or_devices_gives_another_secret() {
    PageAccess page;
    page.hash = std::string(64, '1');
    page.devices = "aa";
    const std::string secret = deviceSecret(hmacHex, page);
    PageAccess loggedOut = page;
    loggedOut.devices = "ab";
    PageAccess newPassword = page;
    newPassword.hash = std::string(64, '2');
    TEST_ASSERT_TRUE(secret != deviceSecret(hmacHex, loggedOut));
    TEST_ASSERT_TRUE(secret != deviceSecret(hmacHex, newPassword));
    // Without a password, or before the dashboard made `devices`, there is no secret and nothing to prove.
    SAME("", deviceSecret(hmacHex, PageAccess{}));
    page.devices.clear();
    SAME("", deviceSecret(hmacHex, page));
    SAME("", sessionProof(hmacHex, "", "challenge"));
}

void test_what_is_sent_for_one_thing_is_nothing_for_another() {
    PageAccess page;
    page.hash = std::string(64, '1');
    page.devices = "aa";
    const std::string secret = deviceSecret(hmacHex, page);
    const std::string c = std::string(64, 'c');
    const std::string all[] = {loginProof(hmacHex, page, c), secret, sessionProof(hmacHex, secret, c),
                               sessionKey(hmacHex, secret, c, kId), sessionKey(hmacHex, secret, c, "0123456789abcdee")};
    for (size_t i = 0; i < 5; ++i) {
        for (size_t j = i + 1; j < 5; ++j) TEST_ASSERT_TRUE(all[i] != all[j]);
    }
}

void test_a_request_that_was_changed_is_not_accepted() {
    Sessions sessions;
    sessions.open(kId, kKey);
    RequestCode code;
    const std::string header = codeOf(kPut, 1, sha256Hex("[]"));
    const std::string other = sha256Hex("[1]");
    const RequestLine changed[] = {
        {"POST", kPut.uri, kPut.contentType},                                         // method
        {kPut.method, "/api/profiles/filx?id=a&name=signals.json", kPut.contentType},  // path
        {kPut.method, "/api/profiles/file?id=b&name=signals.json", kPut.contentType},  // query
        {kPut.method, "/api/profiles/file", kPut.contentType},
        {kPut.method, kPut.uri + "&x=1", kPut.contentType},
        {kPut.method, kPut.uri, "application/json"},  // content type
        {kPut.method, kPut.uri, ""},
    };
    for (const RequestLine& line : changed) STATE(Unknown, sessions.check(hmacHex, header, line, code));
    // Another number, other content, another session.
    std::string h = header;
    h.replace(17, 1, "2");
    STATE(Unknown, sessions.check(hmacHex, h, kPut, code));
    h = header;
    h.replace(19, 64, other);
    STATE(Unknown, sessions.check(hmacHex, h, kPut, code));
    h = header;
    h[0] = '1';
    STATE(Unknown, sessions.check(hmacHex, h, kPut, code));
    h = header;
    h.back() = h.back() == '0' ? '1' : '0';
    STATE(Unknown, sessions.check(hmacHex, h, kPut, code));
    // None of that used the number up.
    STATE(Right, sessions.check(hmacHex, header, kPut, code));
    SAME(sha256Hex("[]"), code.content);
}

void test_a_request_counts_once() {
    Sessions sessions;
    sessions.open(kId, kKey);
    RequestCode code;
    const std::string header = codeOf(kGet, 7);
    STATE(Right, sessions.check(hmacHex, header, kGet, code));
    code = RequestCode{};
    STATE(Repeated, sessions.check(hmacHex, header, kGet, code));
    SAME(kId, code.session);  // to find the answer of the first
    TEST_ASSERT_EQUAL_UINT32(7, code.counter);
    STATE(Right, sessions.check(hmacHex, codeOf(kGet, 8), kGet, code));
    STATE(Repeated, sessions.check(hmacHex, header, kGet, code));
}

void test_a_header_that_is_no_code() {
    RequestCode out;
    out.session = "untouched";
    const std::string good = codeOf(kGet, 1);
    const std::string rest = good.substr(18);  // ".<content>.<code>"
    const std::string bad[] = {
        "", ".", "...", "x", good + "0", good + ".", good.substr(1), " " + good, kId + ".0" + rest, kId + ".01" + rest,
        kId + "." + rest, kId + ".-1" + rest, kId + ".+1" + rest, kId + ".1a" + rest, kId + ".4294967296" + rest,
        kId + ".99999999999" + rest, "0123456789ABCDEF.1" + rest, std::string(5000, '.'), std::string(5000, 'a')};
    for (const std::string& h : bad) TEST_ASSERT_FALSE_MESSAGE(parseRequestCode(h, out), h.substr(0, 200).c_str());
    SAME("untouched", out.session);
    TEST_ASSERT_TRUE(parseRequestCode(kId + ".4294967295" + rest, out));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, out.counter);

    Sessions sessions;
    STATE(None, sessions.check(hmacHex, "", kGet, out));
    STATE(Unknown, sessions.check(hmacHex, "x", kGet, out));
    STATE(Unknown, sessions.check(hmacHex, good, kGet, out));  // no session is open: a free place is none
}

void test_requests_overtake_each_other() {
    CounterWindow w;
    for (const uint32_t n : {3u, 1u, 2u, 6u, 4u, 300u, 299u, 45u}) {
        TEST_ASSERT_FALSE_MESSAGE(w.used(n), std::to_string(n).c_str());
        w.use(n);
        TEST_ASSERT_TRUE_MESSAGE(w.used(n), std::to_string(n).c_str());
    }
    for (const uint32_t n : {0u, 1u, 2u, 3u, 5u, 44u}) TEST_ASSERT_TRUE_MESSAGE(w.used(n), "too old to know");
    TEST_ASSERT_FALSE(w.used(46));
    TEST_ASSERT_FALSE(w.used(298));
    TEST_ASSERT_FALSE(w.used(301));
}

// Against a list of every number that was used.
void test_the_window_forgets_nothing() {
    static bool seen[6000];
    CounterWindow w;
    uint32_t top = 0;
    uint32_t random = 1;
    for (int i = 0; i < 20000; ++i) {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        const uint32_t ahead = i % 50 == 0 ? random % 600 : random % 5;
        const uint32_t n = i % 3 == 0 ? top + ahead : (top > random % 300 ? top - random % 300 : 1);
        if (n == 0 || n >= 6000) continue;
        const bool old = top >= n && top - n >= CounterWindow::kSize;
        TEST_ASSERT_EQUAL_MESSAGE(old || seen[n], w.used(n), std::to_string(n).c_str());
        if (w.used(n)) continue;
        w.use(n);
        seen[n] = true;
        if (n > top) top = n;
    }
    TEST_ASSERT_TRUE(top > 3000);
    CounterWindow high;
    high.use(0xFFFFFFFFu);
    TEST_ASSERT_TRUE(high.used(0xFFFFFFFFu));
    TEST_ASSERT_FALSE(high.used(0xFFFFFFFEu));
    TEST_ASSERT_TRUE(high.used(1));
}

void test_every_tab_has_its_own_session_and_numbers() {
    Sessions sessions;
    const std::string other = "fedcba9876543210";
    const std::string otherKey(64, 'b');
    sessions.open(kId, kKey);
    sessions.open(other, otherKey);
    RequestCode code;
    STATE(Right, sessions.check(hmacHex, codeOf(kGet, 1), kGet, code));
    STATE(Right, sessions.check(hmacHex, codeOf(kGet, 1, kEmpty, other, otherKey), kGet, code));
    STATE(Repeated, sessions.check(hmacHex, codeOf(kGet, 1), kGet, code));
    // A code of the one does nothing in the other.
    STATE(Unknown, sessions.check(hmacHex, codeOf(kGet, 2, kEmpty, other, kKey), kGet, code));
    sessions.clear();
    STATE(Unknown, sessions.check(hmacHex, codeOf(kGet, 3), kGet, code));
}

std::string idOf(size_t n) {
    std::string id = std::to_string(n);
    return std::string(16 - id.size(), '0') + id;
}

void test_a_new_session_takes_the_place_of_the_one_not_used_for_longest() {
    Sessions sessions;
    RequestCode code;
    for (size_t i = 0; i < Sessions::kPlaces; ++i) sessions.open(idOf(i), kKey);
    // The first is used, so the second is the one that goes.
    STATE(Right, sessions.check(hmacHex, codeOf(kGet, 1, kEmpty, idOf(0)), kGet, code));
    // A wrong code does not count as use.
    STATE(Unknown, sessions.check(hmacHex, codeOf(kGet, 1, kEmpty, idOf(1), std::string(64, 'b')), kGet, code));
    sessions.open(idOf(99), kKey);
    STATE(Right, sessions.check(hmacHex, codeOf(kGet, 2, kEmpty, idOf(0)), kGet, code));
    STATE(Unknown, sessions.check(hmacHex, codeOf(kGet, 1, kEmpty, idOf(1)), kGet, code));
    STATE(Right, sessions.check(hmacHex, codeOf(kGet, 1, kEmpty, idOf(2)), kGet, code));
    STATE(Right, sessions.check(hmacHex, codeOf(kGet, 1, kEmpty, idOf(99)), kGet, code));
}

Challenges challenges() {
    Challenges c;
    c.begin(hmacHex, std::string(64, 'e'));
    return c;
}

const std::string kRandom = "00112233445566778899aabb";

void test_a_challenge_counts_once() {
    Challenges c = challenges();
    const std::string a = c.make(kRandom, 1000);
    const std::string b = c.make("ffeeddccbbaa998877665544", 1000);
    TEST_ASSERT_EQUAL(64, a.size());
    TEST_ASSERT_TRUE(a != b);
    TEST_ASSERT_TRUE(c.open(a, 1000));
    TEST_ASSERT_TRUE(c.open(b, 2000));
    c.use(b);
    TEST_ASSERT_FALSE(c.open(b, 2000));  // an answer that was overheard does not work again
    TEST_ASSERT_TRUE(c.open(a, 2000));
}

void test_a_challenge_lasts_half_a_minute() {
    for (const uint32_t start : {0u, 5000u, 0xFFFFF000u}) {  // also across the wrap of millis()
        const Challenges c = challenges();
        const std::string a = c.make(kRandom, start);
        TEST_ASSERT_TRUE(c.open(a, start + Challenges::kLifeMs - 1));
        TEST_ASSERT_FALSE(c.open(a, start + Challenges::kLifeMs));
        TEST_ASSERT_FALSE(c.open(a, start + 0x80000000u));
        TEST_ASSERT_FALSE(c.open(a, start + 0xC0000000u));
    }
}

void test_only_the_dashboard_makes_challenges() {
    const Challenges c = challenges();
    const std::string a = c.make(kRandom, 1000);
    std::string later = a;
    later.replace(0, 8, "0000ffff");
    TEST_ASSERT_FALSE(c.open(later, 0xffff));
    for (const std::string& bad : {std::string(), std::string("x"), std::string(64, '0'), a.substr(1), a + "0"}) {
        TEST_ASSERT_FALSE(c.open(bad, 1000));
    }
    // Of before a restart: another key.
    Challenges restarted;
    restarted.begin(hmacHex, std::string(64, 'f'));
    TEST_ASSERT_FALSE(restarted.open(a, 1000));
    // Before begin() there are none.
    TEST_ASSERT_FALSE(Challenges().open(a, 1000));
}

void test_asking_for_many_challenges_takes_nobody_elses() {
    Challenges c = challenges();
    const std::string mine = c.make(kRandom, 1000);
    for (int i = 0; i < 1000; ++i) c.make(kRandom.substr(0, 8) + idOf(size_t(i)), 1001);
    TEST_ASSERT_TRUE(c.open(mine, 1002));
    c.use(mine);
    for (size_t i = 0; i + 1 < Challenges::kUsed; ++i) c.use(c.make(kRandom.substr(0, 8) + idOf(i), 1001));
    TEST_ASSERT_FALSE(c.open(mine, 1003));
}

RequestCode numbered(uint32_t counter, const std::string& id = kId) {
    RequestCode code;
    code.session = id;
    code.counter = counter;
    return code;
}

void test_the_answers_to_the_last_changes() {
    LastAnswers answers;
    TEST_ASSERT_NULL(answers.find(numbered(1)));
    TEST_ASSERT_NULL(answers.find(RequestCode{}));  // a free place is no answer
    answers.keep(numbered(1), {true, "200 OK", "{\"ok\":true}"});
    answers.keep(numbered(2), LastAnswers::Answer{});
    TEST_ASSERT_NOT_NULL(answers.find(numbered(1)));
    TEST_ASSERT_TRUE(answers.find(numbered(1))->whole);
    SAME("200 OK", answers.find(numbered(1))->status);
    SAME("{\"ok\":true}", answers.find(numbered(1))->json);
    TEST_ASSERT_FALSE(answers.find(numbered(2))->whole);
    TEST_ASSERT_NULL(answers.find(numbered(1, "fedcba9876543210")));
    answers.keep(numbered(3), {true, "200 OK", std::string(LastAnswers::kMaxBytes + 1, 'x')});
    TEST_ASSERT_NULL(answers.find(numbered(3)));
    for (uint32_t n = 10; n < 10 + LastAnswers::kPlaces; ++n) answers.keep(numbered(n), {true, "200 OK", "{}"});
    TEST_ASSERT_NULL(answers.find(numbered(1)));
    TEST_ASSERT_NOT_NULL(answers.find(numbered(10)));
    answers.clear();
    TEST_ASSERT_NULL(answers.find(numbered(10)));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_examples_that_the_page_is_tested_with);
    RUN_TEST(test_a_new_password_or_devices_gives_another_secret);
    RUN_TEST(test_what_is_sent_for_one_thing_is_nothing_for_another);
    RUN_TEST(test_a_request_that_was_changed_is_not_accepted);
    RUN_TEST(test_a_request_counts_once);
    RUN_TEST(test_a_header_that_is_no_code);
    RUN_TEST(test_requests_overtake_each_other);
    RUN_TEST(test_the_window_forgets_nothing);
    RUN_TEST(test_every_tab_has_its_own_session_and_numbers);
    RUN_TEST(test_a_new_session_takes_the_place_of_the_one_not_used_for_longest);
    RUN_TEST(test_a_challenge_counts_once);
    RUN_TEST(test_a_challenge_lasts_half_a_minute);
    RUN_TEST(test_only_the_dashboard_makes_challenges);
    RUN_TEST(test_asking_for_many_challenges_takes_nobody_elses);
    RUN_TEST(test_the_answers_to_the_last_changes);
    return UNITY_END();
}
