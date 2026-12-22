// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "match_engine/helpers.hpp"
#include "voice_core/pcm.hpp"
#include "voice_core/referee.hpp"
#include "voice_core/tool_dispatcher.hpp"

using namespace beachref;
using namespace beachref::test;
using namespace beachref::voice;

namespace {

std::string read_file(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

std::string prompt(const char* name) { return read_file(std::string(BEACHREF_PROMPTS_DIR) + "/" + name); }

MatchEngine sharks_gulls() {
  MatchConfig c = make_config();
  c.team_a.name = "Sharks";
  c.team_b.name = "Gulls";
  return make_engine(c);
}

/// A scripted Gemini: answers the requests in order and keeps them.
struct FakeGemini {
  std::vector<HttpReply> replies;
  std::vector<std::string> urls, bodies;
  std::vector<std::string> keys;  // x-goog-api-key per request
  HttpPost post() {
    return [this](const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
                  const std::string& body, HttpReply* reply) {
      urls.push_back(url);
      bodies.push_back(body);
      for (const auto& h : headers)
        if (h.first == "x-goog-api-key") keys.push_back(h.second);
      if (urls.size() > replies.size()) return false;
      *reply = replies[urls.size() - 1];
      return reply->status != 0;
    };
  }
};

HttpReply ok(const std::string& parts_json) {
  return HttpReply{200, "{\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":" + parts_json + "}}]}"};
}

struct Fixture {
  MatchEngine engine = sharks_gulls();
  ToolDispatcher dispatcher{engine};
  Referee referee;
  std::vector<std::string> ran;

  Fixture() {
    RefereeConfig cfg;
    cfg.api_key = "test-key";
    cfg.models = "model-a,model-b";
    cfg.persona_style = "Calm.";
    cfg.system_prompt = prompt("system_prompt.md");
    cfg.tools_json = prompt("tools.json");
    std::string err;
    EXPECT_TRUE(referee.configure(cfg, &err)) << err;
  }
  Referee::Snapshot snapshot() {
    return [this] { return BoardSnapshot::of(engine); };
  }
  Referee::Exec exec() {
    return [this](const std::string& name, const std::string& args) {
      ran.push_back(name);
      return dispatcher.call(name, args, 1000).json;
    };
  }
};

const std::vector<int16_t> kClip(1600, 100);  // 0.1 s

}  // namespace

TEST(Base64, KnownVectorsAndRoundTrip) {
  const std::string man = "Man";
  EXPECT_EQ(base64_encode(reinterpret_cast<const uint8_t*>(man.data()), 3), "TWFu");
  EXPECT_EQ(base64_encode(reinterpret_cast<const uint8_t*>(man.data()), 2), "TWE=");
  EXPECT_EQ(base64_encode(reinterpret_cast<const uint8_t*>(man.data()), 1), "TQ==");
  std::string bytes;
  for (int i = 0; i < 256; ++i) bytes.push_back(static_cast<char>(i));
  std::string back;
  ASSERT_TRUE(base64_decode(base64_encode(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()), &back));
  EXPECT_EQ(back, bytes);
  EXPECT_FALSE(base64_decode("TW*u", &back));
}

TEST(Pcm, ParseWavAndResample) {
  std::vector<int16_t> tone = sine_tone(24000, 440, 100);
  std::vector<int16_t> mono;
  uint32_t rate = 0;
  ASSERT_TRUE(parse_wav(wav_file(tone.data(), tone.size(), 24000, 1), &mono, &rate));
  EXPECT_EQ(rate, 24000u);
  EXPECT_EQ(mono, tone);
  const std::vector<int16_t> stereo = mono_to_stereo(tone);
  ASSERT_TRUE(parse_wav(wav_file(stereo.data(), stereo.size(), 24000, 2), &mono, &rate));
  EXPECT_EQ(mono, tone);  // first channel
  EXPECT_FALSE(parse_wav("RIFFxxxxWAVE", &mono, &rate));
  EXPECT_FALSE(parse_wav(wav_file(tone.data(), tone.size(), 0, 1), &mono, &rate)) << "sample rate 0";

  const std::vector<int16_t> down = resample(tone.data(), tone.size(), 24000, 16000);
  EXPECT_EQ(down.size(), tone.size() * 2 / 3);
  // Still a 440 Hz tone of about the same level.
  const auto lv_in = channel_levels(tone.data(), tone.size(), 1)[0];
  const auto lv_out = channel_levels(down.data(), down.size(), 1)[0];
  EXPECT_NEAR(lv_out.rms, lv_in.rms, lv_in.rms * 0.05);
}

TEST(ScoreGuard, AcceptsWhatTheEngineBacks) {
  MatchEngine e = sharks_gulls();
  play_to(e, 12, 10);
  const BoardSnapshot b = BoardSnapshot::of(e);
  EXPECT_TRUE(Referee::score_violations("Sharks 12, Gulls 10.", b).empty());
  EXPECT_TRUE(Referee::score_violations("It is 12-10, or 10 to 12 for the Gulls.", b).empty());
  EXPECT_TRUE(Referee::score_violations("Break at 10:05, back by 3 pm; a 4-0 run!", b).empty());
  EXPECT_TRUE(Referee::score_violations("Sets 0-0. Player 7 serves.", b).empty());
  EXPECT_EQ(Referee::score_violations("Sharks 13, Gulls 10 and it is 13-10.", b),
            (std::vector<std::string>{"13-10", "Sharks 13"}));
  EXPECT_EQ(Referee::score_violations("gulls have 11", b), (std::vector<std::string>{"gulls have 11"}));
  EXPECT_EQ(Referee::score_violations("12 \xE2\x80\x93 11", b).size(), 1u);
  EXPECT_EQ(Referee::scrub_scores("Sharks 12, Gulls 10, 12-10. Nice.", b), "Sharks <score>, Gulls <score>, <score>. Nice.");
  // A team name inside another word is not the team: "Seagulls 3", "Sharksville 4".
  EXPECT_TRUE(Referee::score_violations("Seagulls 3 times over the net; Sharksville 4 ever.", b).empty());
  EXPECT_EQ(Referee::scrub_scores("Seagulls 3 times.", b), "Seagulls 3 times.");
}

TEST(ScoreGuard, NumbersThatAreNotTheScore) {
  MatchEngine e = sharks_gulls();
  play_to(e, 12, 10);
  const BoardSnapshot b = BoardSnapshot::of(e);
  for (const char* ok_text : {"Sharks 12, Gulls 10. Sets: Sharks 0, Gulls 0.",
                              "Set 1: 12-10, Sharks lead.",
                              "Sharks have 1 timeout left, 2:30 left in the break.",
                              "Sharks won 3 points in a row; Gulls 4 in a row.",
                              "Point Gulls, 12-10. We do it 4 all the time."})
    EXPECT_TRUE(Referee::score_violations(ok_text, b).empty()) << ok_text;
  for (const char* wrong : {"12 \xE2\x80\x94 11", "12 \xE2\x88\x92 11", "It is 9 all!",
                            "9-all", "Set 1: 12-11", "Sharks have 1"})
    EXPECT_EQ(Referee::score_violations(wrong, b).size(), 1u) << wrong;
  EXPECT_EQ(Referee::scrub_scores("It was 9 all, 12 \xE2\x80\x94 11.", b), "It was <score>, <score>.");
}

// Whatever the engine itself announces must pass, with every kind of team name.
TEST(ScoreGuard, AcceptsEveryAnnouncement) {
  for (const char* names : {"Team 1|Team 2", "Sharks|Gulls", "Court 21|Gulls"}) {
    const std::string n(names);
    MatchConfig cfg;
    cfg.best_of_sets = 3;
    cfg.team_a.name = n.substr(0, n.find('|'));
    cfg.team_b.name = n.substr(n.find('|') + 1);
    cfg.team_a.players = {"Ann", "Bo"};
    MatchEngine e = make_engine(cfg);
    for (int i = 0; !e.is_match_over() && i < 400; ++i) {
      // Side-outs, runs, a 24-22 set to A, one to B, then the decider.
      const int set = e.current_set();
      const bool a = set == 1 ? i % 3 == 0 : i % 5 < 3;
      ASSERT_EQ(e.add_point(a ? Team::A : Team::B).status, Status::Ok);
      const std::string said = ToolDispatcher::announcement(e);
      EXPECT_EQ(Referee::score_violations(said, BoardSnapshot::of(e)), std::vector<std::string>{}) << said;
    }
    EXPECT_TRUE(e.is_match_over());
  }
}

TEST(ScoreGuard, FinishedSetsMayBeQuoted) {
  MatchEngine e = make_engine(make_config({"Anna", "Alex"}, {"Boris", "Bea"}, 21, 3));
  win_set(e, Team::A);
  const BoardSnapshot b = BoardSnapshot::of(e);
  ASSERT_EQ(b.finished_sets.size(), 1u);
  const std::string quoted = std::to_string(b.finished_sets[0].first) + "-" + std::to_string(b.finished_sets[0].second);
  EXPECT_TRUE(Referee::score_violations("They took the first set " + quoted + ".", b).empty());
  EXPECT_TRUE(Referee::score_violations("Sets 1-0.", b).empty());
}

TEST(Referee, ConfiguresFromTheRealToolsJson) {
  Fixture f;
  EXPECT_TRUE(f.referee.configured());
  Referee r;
  std::string err;
  RefereeConfig bad;
  bad.tools_json = "{\"tools\":[]}";
  EXPECT_FALSE(r.configure(bad, &err));
  EXPECT_FALSE(r.configured());
  EXPECT_FALSE(r.configure(bad, nullptr));  // no error wanted: no crash
}

TEST(Referee, ToolCallThenReply) {
  Fixture f;
  FakeGemini g;
  g.replies = {
      ok("[{\"functionCall\":{\"name\":\"add_point\",\"args\":{\"team\":\"A\",\"reason\":\"ace\"}},"
         "\"thoughtSignature\":\"c2ln\"}]"),
      ok("[{\"text\":\"Thinking...\",\"thought\":true},{\"text\":\"Ace! Sharks 1, Gulls 0.\"}]"),
  };
  const TurnResult r = f.referee.turn(kClip, "", f.snapshot(), f.exec(), g.post());
  ASSERT_TRUE(r.ok) << r.error;
  EXPECT_EQ(r.text, "Ace! Sharks 1, Gulls 0.");
  EXPECT_FALSE(r.guarded);
  EXPECT_EQ(r.tools, (std::vector<std::string>{"add_point"}));
  EXPECT_EQ(r.model, "model-a");
  EXPECT_EQ(r.rounds, 1);
  EXPECT_EQ(f.engine.score(Team::A), 1);
  EXPECT_FALSE(r.announcement.empty());

  ASSERT_EQ(g.bodies.size(), 2u);
  EXPECT_EQ(g.urls[0], std::string(Referee::kApiBase) + "model-a:generateContent");
  EXPECT_EQ(g.keys, (std::vector<std::string>{"test-key", "test-key"}));
  const std::string& first = g.bodies[0];
  EXPECT_TRUE(contains(first, "Team A is \\\"Sharks\\\""));  // the system prompt, filled in
  EXPECT_TRUE(contains(first, "\"functionDeclarations\""));
  EXPECT_TRUE(contains(first, "\"parametersJsonSchema\""));
  EXPECT_TRUE(contains(first, "\"inlineData\":{\"mimeType\":\"audio/wav\",\"data\":\"UklGR"));  // "RIFF"
  EXPECT_TRUE(contains(first, "attached as audio"));
  EXPECT_FALSE(contains(first, "test-key"));  // the key goes in a header only
  // The second request echoes the model's turn (thought signature) and answers the call.
  EXPECT_TRUE(contains(g.bodies[1], "\"thoughtSignature\":\"c2ln\""));
  EXPECT_TRUE(contains(g.bodies[1], "{\"functionResponse\":{\"name\":\"add_point\",\"response\":{\"ok\":true"));
  // Every request parses as JSON.
  for (const std::string& body : g.bodies) {
    json::JsonValue v;
    std::string err;
    EXPECT_TRUE(json::parse_json(body, &v, &err)) << err;
  }
}

TEST(Referee, WrongScoreIsReplacedByTheAnnouncement) {
  Fixture f;
  FakeGemini g;
  g.replies = {ok("[{\"functionCall\":{\"name\":\"add_point\",\"args\":{\"team\":\"B\"}}}]"),
               ok("[{\"text\":\"Gulls lead 5-0!\"}]")};
  const TurnResult r = f.referee.turn({}, "point gulls", f.snapshot(), f.exec(), g.post());
  ASSERT_TRUE(r.ok);
  EXPECT_TRUE(r.guarded);
  EXPECT_EQ(r.text, r.announcement);
  EXPECT_TRUE(contains(g.bodies[0], "Player said: \\\"point gulls\\\""));
  EXPECT_FALSE(contains(g.bodies[0], "inlineData"));
}

TEST(Referee, NoToolGuardUsesQueryStatus) {
  Fixture f;
  FakeGemini g;
  g.replies = {ok("[{\"text\":\"Sharks 9, Gulls 9.\"}]")};
  const TurnResult r = f.referee.turn({}, "score?", f.snapshot(), f.exec(), g.post());
  EXPECT_TRUE(r.guarded);
  EXPECT_EQ(f.ran, (std::vector<std::string>{"query_status"}));
  EXPECT_FALSE(r.text.empty());
}

TEST(Referee, MemoryIsScrubbedAndShort) {
  Fixture f;
  FakeGemini g;
  g.replies = {ok("[{\"text\":\"Sharks 0, Gulls 0. Play on.\"}]"), ok("[{\"text\":\"Two.\"}]"),
               ok("[{\"text\":\"Three.\"}]"), ok("[{\"text\":\"Four.\"}]")};
  for (int i = 0; i < 3; ++i) f.referee.turn({}, "hi", f.snapshot(), f.exec(), g.post());
  EXPECT_TRUE(contains(g.bodies[1], "Sharks <score>, Gulls <score>. Play on."));
  EXPECT_EQ(f.referee.memory(), (std::vector<std::string>{"Two.", "Three."}));
}

TEST(Referee, BusyModelIsRetriedThenTheNextOneSticks) {
  Fixture f;
  FakeGemini g;
  g.replies = {HttpReply{503, "{}"}, HttpReply{503, "{}"},
               ok("[{\"functionCall\":{\"name\":\"query_status\",\"args\":{}}}]"), ok("[{\"text\":\"Fine.\"}]"),
               ok("[{\"text\":\"Again.\"}]")};
  TurnResult r = f.referee.turn({}, "status", f.snapshot(), f.exec(), g.post());
  ASSERT_TRUE(r.ok) << r.error;
  EXPECT_EQ(r.model, "model-b");
  ASSERT_EQ(g.urls.size(), 4u);
  EXPECT_TRUE(contains(g.urls[0], "model-a"));
  EXPECT_TRUE(contains(g.urls[1], "model-a"));
  EXPECT_TRUE(contains(g.urls[2], "model-b"));
  EXPECT_TRUE(contains(g.urls[3], "model-b"));  // the conversation sticks to it
  // The model that worked goes first next turn.
  r = f.referee.turn({}, "status", f.snapshot(), f.exec(), g.post());
  EXPECT_TRUE(contains(g.urls[4], "model-b"));
}

TEST(Referee, QuotaErrorsReportWithoutTheKey) {
  Fixture f;
  FakeGemini g;
  g.replies = {HttpReply{429, "{\"error\":{\"code\":429,\"message\":\"Quota exceeded\"}}"},
               HttpReply{404, "{\"error\":{\"message\":\"model not found\"}}"}};
  const TurnResult r = f.referee.turn(kClip, "", f.snapshot(), f.exec(), g.post());
  EXPECT_FALSE(r.ok);
  EXPECT_EQ(r.error, "model-a: HTTP 429: Quota exceeded; model-b: HTTP 404: model not found");
  EXPECT_EQ(g.urls.size(), 2u);  // 4xx: no retry
}

TEST(Referee, FailedFollowUpStillSaysWhatTheToolsDid) {
  Fixture f;
  FakeGemini g;
  g.replies = {ok("[{\"functionCall\":{\"name\":\"add_point\",\"args\":{\"team\":\"A\"}}}]"),
               HttpReply{404, "{\"error\":{\"message\":\"gone\"}}"}};
  const TurnResult r = f.referee.turn({}, "point sharks", f.snapshot(), f.exec(), g.post());
  EXPECT_TRUE(r.ok);  // the point was scored
  EXPECT_EQ(f.engine.score(Team::A), 1);
  EXPECT_FALSE(r.announcement.empty());
  EXPECT_EQ(r.text, r.announcement);
  EXPECT_TRUE(contains(r.error, "gone"));  // kept for the log
}

TEST(Referee, ToolRoundsAreLimited) {
  Fixture f;
  FakeGemini g;
  for (int i = 0; i < 6; ++i) g.replies.push_back(ok("[{\"functionCall\":{\"name\":\"query_status\",\"args\":{}}}]"));
  const TurnResult r = f.referee.turn({}, "loop", f.snapshot(), f.exec(), g.post());
  EXPECT_EQ(r.rounds, Referee::kMaxToolRounds);
  EXPECT_EQ(g.urls.size(), static_cast<std::size_t>(Referee::kMaxToolRounds + 1));
  EXPECT_EQ(r.text, r.announcement);
}

TEST(Referee, SpeakDecodesRawPcmAndWav) {
  Fixture f;
  const std::vector<int16_t> tone = sine_tone(24000, 300, 300);
  std::string raw(reinterpret_cast<const char*>(tone.data()), tone.size() * 2);  // little-endian host
  const std::string wav = wav_file(tone.data(), tone.size(), 24000, 1);
  auto b64 = [](const std::string& s) { return base64_encode(reinterpret_cast<const uint8_t*>(s.data()), s.size()); };
  FakeGemini g;
  g.replies = {HttpReply{429, "{}"},
               ok("[{\"inlineData\":{\"mimeType\":\"audio/L16;codec=pcm;rate=24000\",\"data\":\"" + b64(raw) + "\"}}]"),
               ok("[{\"inlineData\":{\"mimeType\":\"audio/wav\",\"data\":\"" + b64(wav) + "\"}}]")};
  std::vector<int16_t> pcm;
  std::string err;
  ASSERT_TRUE(f.referee.speak("Nice serve.", g.post(), &pcm, &err)) << err;
  EXPECT_EQ(pcm.size(), tone.size() * 2 / 3);
  EXPECT_TRUE(contains(g.bodies[0], "\"voiceName\":\"Puck\""));
  EXPECT_TRUE(contains(g.bodies[0], "\"text\":\"Nice serve.\""));
  EXPECT_TRUE(contains(g.urls[0], "gemini-3.1-flash-tts-preview"));
  EXPECT_TRUE(contains(g.urls[1], "gemini-3.8-flash-lite-tts"));
  // That model goes first next time; WAV answers work too.
  ASSERT_TRUE(f.referee.speak("Again.", g.post(), &pcm, &err)) << err;
  EXPECT_TRUE(contains(g.urls[2], "gemini-3.8-flash-lite-tts"));
  EXPECT_EQ(pcm.size(), tone.size() * 2 / 3);
}

TEST(Referee, SpeakFailsWhenNoModelAnswers) {
  Fixture f;
  FakeGemini g;  // no replies: no answer at all
  std::vector<int16_t> pcm;
  std::string err;
  EXPECT_FALSE(f.referee.speak("Hi.", g.post(), &pcm, &err));
  EXPECT_TRUE(pcm.empty());
  EXPECT_TRUE(contains(err, "no answer"));
  EXPECT_FALSE(f.referee.speak("Hi.", g.post(), &pcm, nullptr));  // no error wanted: no crash
}
