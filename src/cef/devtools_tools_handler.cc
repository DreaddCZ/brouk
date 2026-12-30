#include "cef/devtools_tools_handler.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cef/json_util.h"
#include "core/devtools_tools.h"
#include "core/internal_pages.h"
#include "core/request_log.h"
#include "core/request_rules.h"
#include "core/security_check.h"
#include "core/service_workers.h"
#include "core/tab_environment.h"
#include "core/utf8_text.h"
#include "include/cef_parser.h"
#include "include/wrapper/cef_helpers.h"

namespace brouk {

namespace {

// Exports with response bodies are large: the page allows 8 MB of them, which
// escaping and UTF-8 can make several times longer.
constexpr std::size_t kMaxRequestBytes = std::size_t{64} * 1024 * 1024;
constexpr int kBadRequest = 400;
constexpr int kFailed = 500;

std::string ToJson(const CefRefPtr<CefDictionaryValue>& dictionary) {
  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetDictionary(dictionary);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
}

CefRefPtr<CefListValue> HeaderList(const Headers& headers) {
  CefRefPtr<CefListValue> list = CefListValue::Create();
  std::size_t index = 0;
  for (const auto& [name, value] : headers) {
    CefRefPtr<CefListValue> pair = CefListValue::Create();
    pair->SetString(0, name);
    pair->SetString(1, value);
    list->SetList(index++, pair);
  }
  return list;
}

CefRefPtr<CefDictionaryValue> Summary(const RecordedRequest& entry) {
  CefRefPtr<CefDictionaryValue> item = CefDictionaryValue::Create();
  item->SetDouble("seq", static_cast<double>(entry.seq));
  item->SetString("id", entry.id);
  item->SetString("url", entry.url);
  item->SetString("method", entry.method);
  item->SetString("type", entry.type);
  item->SetInt("status", entry.status);
  item->SetString("mimeType", entry.mime_type);
  item->SetBool("finished", entry.finished);
  item->SetString("error", entry.error);
  item->SetDouble("started", entry.started);
  item->SetDouble("duration", entry.duration);
  item->SetDouble("size", static_cast<double>(entry.encoded_bytes));
  return item;
}

CefRefPtr<CefDictionaryValue> WithHeaders(const RecordedRequest& entry) {
  CefRefPtr<CefDictionaryValue> item = Summary(entry);
  item->SetList("requestHeaders", HeaderList(entry.request_headers));
  item->SetList("responseHeaders", HeaderList(entry.response_headers));
  return item;
}

constexpr std::string_view kHiddenFindingsFile = "security-check.yaml";

CefRefPtr<CefDictionaryValue> EnvironmentJson(const TabEnvironment& env) {
  CefRefPtr<CefDictionaryValue> json = CefDictionaryValue::Create();
  if (!env.time_zone.empty()) {
    json->SetString("timeZone", env.time_zone);
  }
  if (!env.languages.empty()) {
    CefRefPtr<CefListValue> list = CefListValue::Create();
    for (std::size_t i = 0; i < env.languages.size(); ++i) {
      list->SetString(i, env.languages[i]);
    }
    json->SetList("languages", list);
  }
  if (env.location) {
    CefRefPtr<CefDictionaryValue> location = CefDictionaryValue::Create();
    if (env.location->unavailable) {
      location->SetBool("unavailable", true);
    } else {
      location->SetDouble("latitude", env.location->latitude);
      location->SetDouble("longitude", env.location->longitude);
      location->SetDouble("accuracy", env.location->accuracy);
      location->SetString("label", env.location->label);
    }
    json->SetDictionary("location", location);
  }
  if (!env.user_agent_preset.empty()) {
    json->SetString("userAgentPreset", env.user_agent_preset);
  } else if (!env.user_agent.empty()) {
    json->SetString("userAgent", env.user_agent);
  }
  if (!env.color_scheme.empty()) {
    json->SetString("colorScheme", env.color_scheme);
  }
  if (env.reduced_motion) {
    json->SetBool("reducedMotion", true);
  }
  return json;
}

double NumberOf(const CefRefPtr<CefDictionaryValue>& dict, const char* key) {
  return dict->GetType(key) == VTYPE_DOUBLE ? dict->GetDouble(key)
         : dict->GetType(key) == VTYPE_INT  ? dict->GetInt(key)
                                            : std::nan("");
}

// The page's environment message; nullopt when it is malformed (values are
// checked separately, with messages).
std::optional<TabEnvironment> EnvironmentFrom(
    const CefRefPtr<CefDictionaryValue>& message) {
  constexpr std::size_t kMaxField = 1024;
  auto text = [&](const char* key) -> std::optional<std::string> {
    if (message->GetType(key) == VTYPE_NULL || !message->HasKey(key)) {
      return std::string();
    }
    if (message->GetType(key) != VTYPE_STRING) {
      return std::nullopt;
    }
    std::string value = message->GetString(key).ToString();
    return value.size() <= kMaxField ? std::optional(value) : std::nullopt;
  };
  TabEnvironment env;
  std::optional<std::string> zone = text("timeZone");
  std::optional<std::string> preset = text("userAgentPreset");
  std::optional<std::string> agent = text("userAgent");
  std::optional<std::string> scheme = text("colorScheme");
  if (!zone || !preset || !agent || !scheme) {
    return std::nullopt;
  }
  env.time_zone = *zone;
  env.user_agent_preset = *preset;
  env.user_agent = *agent;
  env.color_scheme = *scheme;
  env.reduced_motion = message->GetType("reducedMotion") == VTYPE_BOOL &&
                       message->GetBool("reducedMotion");
  if (message->HasKey("languages")) {
    if (message->GetType("languages") != VTYPE_LIST) {
      return std::nullopt;
    }
    CefRefPtr<CefListValue> list = message->GetList("languages");
    for (std::size_t i = 0; i < list->GetSize() && i < 20; ++i) {
      if (list->GetType(i) != VTYPE_STRING) {
        return std::nullopt;
      }
      env.languages.push_back(list->GetString(i).ToString().substr(0, 64));
    }
  }
  if (message->HasKey("location")) {
    if (message->GetType("location") != VTYPE_DICTIONARY) {
      return std::nullopt;
    }
    CefRefPtr<CefDictionaryValue> at = message->GetDictionary("location");
    TabEnvironment::Location location;
    location.unavailable =
        at->GetType("unavailable") == VTYPE_BOOL && at->GetBool("unavailable");
    if (!location.unavailable) {
      location.latitude = NumberOf(at, "latitude");
      location.longitude = NumberOf(at, "longitude");
      location.accuracy = NumberOf(at, "accuracy");
      location.label =
          at->GetType("label") == VTYPE_STRING
              ? std::string(Utf8Prefix(at->GetString("label").ToString(), 100))
              : std::string();
    }
    env.location = location;
  }
  return env;
}

}  // namespace

bool DevToolsToolsHandler::OnQuery(CefRefPtr<CefBrowser> /*browser*/,
                                   CefRefPtr<CefFrame> frame,
                                   int64_t /*query_id*/,
                                   const CefString& request,
                                   bool persistent,
                                   CefRefPtr<Callback> callback) {
  CEF_REQUIRE_UI_THREAD();
  if (!frame || InternalPageOf(frame->GetURL().ToString()) != "tools") {
    return false;
  }
  std::string text = request.ToString();
  CefRefPtr<CefValue> parsed = text.size() <= kMaxRequestBytes && !persistent
                                   ? ParseJson(text)
                                   : nullptr;
  CefRefPtr<CefDictionaryValue> message =
      parsed && parsed->GetType() == VTYPE_DICTIONARY ? parsed->GetDictionary()
                                                      : nullptr;
  std::string type = message && message->GetType("type") == VTYPE_STRING
                         ? message->GetString("type").ToString()
                         : std::string();
  if (type == "tools.page") {
    CefRefPtr<CefDictionaryValue> answer = CefDictionaryValue::Create();
    answer->SetString("url", channel_->PageUrl());
    answer->SetString("secretHeaders",
                      host_ ? host_->SecretHeaderNames() : std::string());
    callback->Success(ToJson(answer));
    return true;
  }
  if (type == "tools.protocol") {
    std::string method = message->GetType("method") == VTYPE_STRING
                             ? message->GetString("method").ToString()
                             : std::string();
    CefRefPtr<CefDictionaryValue> params =
        message->GetType("params") == VTYPE_DICTIONARY
            ? message->GetDictionary("params")
            : nullptr;
    if (!IsAllowedToolsProtocolMethod(method)) {
      callback->Failure(kBadRequest, "This command is not allowed.");
      return true;
    }
    channel_->Send(method, params,
                   [callback](const CefRefPtr<CefDictionaryValue>& result,
                              const std::string& error) {
                     if (result) {
                       callback->Success(ToJson(result));
                     } else {
                       callback->Failure(kFailed, error);
                     }
                   });
    return true;
  }
  if (type == "tools.serviceWorkers") {
    CefRefPtr<CefListValue> list = CefListValue::Create();
    std::size_t index = 0;
    for (const ServiceWorkerEntry& worker :
         channel_->service_workers().Entries()) {
      CefRefPtr<CefDictionaryValue> item = CefDictionaryValue::Create();
      item->SetString("scope", worker.scope_url);
      item->SetString("script", worker.script_url);
      item->SetString("status", worker.status);
      item->SetString("running", worker.running_status);
      list->SetDictionary(index++, item);
    }
    CefRefPtr<CefDictionaryValue> answer = CefDictionaryValue::Create();
    answer->SetList("workers", list);
    callback->Success(ToJson(answer));
    return true;
  }
  if (type == "tools.requests") {
    const RequestLog& log = channel_->requests();
    double known = message->GetType("version") == VTYPE_DOUBLE
                       ? message->GetDouble("version")
                   : message->GetType("version") == VTYPE_INT
                       ? message->GetInt("version")
                       : -1;
    CefRefPtr<CefDictionaryValue> answer = CefDictionaryValue::Create();
    answer->SetDouble("version", static_cast<double>(log.version()));
    if (known != static_cast<double>(log.version())) {
      CefRefPtr<CefListValue> list = CefListValue::Create();
      std::size_t index = 0;
      for (const RecordedRequest& entry : log.entries()) {
        list->SetDictionary(index++, Summary(entry));
      }
      answer->SetList("requests", list);
    }
    callback->Success(ToJson(answer));
    return true;
  }
  if (type == "tools.request") {
    double seq = message->GetType("seq") == VTYPE_INT ? message->GetInt("seq")
                 : message->GetType("seq") == VTYPE_DOUBLE
                     ? message->GetDouble("seq")
                     : 0;
    const RecordedRequest* entry =
        seq > 0 ? channel_->requests().Find(static_cast<std::uint64_t>(seq))
                : nullptr;
    if (!entry) {
      callback->Failure(kFailed, "This request is no longer recorded.");
      return true;
    }
    CefRefPtr<CefDictionaryValue> answer = WithHeaders(*entry);
    if (entry->post_data) {
      answer->SetString("postData", *entry->post_data);
      answer->SetBool("postDataTruncated", entry->post_data_truncated);
    }
    callback->Success(ToJson(answer));
    return true;
  }
  if (type == "tools.clearRequests") {
    channel_->ClearRequests();
    callback->Success("");
    return true;
  }
  if (type == "tools.tokens") {
    CefRefPtr<CefListValue> list = CefListValue::Create();
    std::size_t index = 0;
    for (const FoundToken& token : FindTokens(channel_->requests(), 200)) {
      CefRefPtr<CefDictionaryValue> item = CefDictionaryValue::Create();
      item->SetString("token", token.token);
      item->SetString("where", token.where);
      list->SetDictionary(index++, item);
    }
    CefRefPtr<CefDictionaryValue> answer = CefDictionaryValue::Create();
    answer->SetList("tokens", list);
    callback->Success(ToJson(answer));
    return true;
  }
  if (type == "tools.save") {
    auto file_from = [](const CefRefPtr<CefDictionaryValue>& dict)
        -> std::optional<ToolsHost::File> {
      if (!dict || dict->GetType("name") != VTYPE_STRING ||
          dict->GetType("content") != VTYPE_STRING) {
        return std::nullopt;
      }
      return ToolsHost::File{dict->GetString("name").ToString(),
                             dict->GetString("content").ToString()};
    };
    std::optional<ToolsHost::File> main = file_from(message);
    std::optional<ToolsHost::File> extra;
    if (message->GetType("extra") == VTYPE_DICTIONARY) {
      extra = file_from(message->GetDictionary("extra"));
    }
    if (!main || !host_) {
      callback->Failure(kBadRequest, "Invalid request.");
      return true;
    }
    host_->SaveFiles(std::move(*main), std::move(extra),
                     [callback](bool saved, const std::string& error) {
                       if (!error.empty()) {
                         callback->Failure(kFailed, error);
                         return;
                       }
                       CefRefPtr<CefDictionaryValue> answer =
                           CefDictionaryValue::Create();
                       answer->SetBool("saved", saved);
                       callback->Success(ToJson(answer));
                     });
    return true;
  }
  if (type == "tools.rules" && host_) {
    ToolsHost::Rules rules = host_->RequestRules();
    CefRefPtr<CefDictionaryValue> answer = CefDictionaryValue::Create();
    answer->SetBool("paused", rules.set.paused);
    CefRefPtr<CefListValue> list = CefListValue::Create();
    std::size_t index = 0;
    for (const RequestRule& rule : rules.set.rules) {
      CefRefPtr<CefDictionaryValue> item = CefDictionaryValue::Create();
      item->SetString("pattern", rule.pattern);
      item->SetString("action",
                      std::string(RequestRuleActionName(rule.action)));
      item->SetString("header", rule.header);
      item->SetString("value", rule.value);
      item->SetBool("enabled", rule.enabled);
      list->SetDictionary(index++, item);
    }
    answer->SetList("rules", list);
    CefRefPtr<CefListValue> problems = CefListValue::Create();
    index = 0;
    for (const std::string& problem : rules.problems) {
      problems->SetString(index++, problem);
    }
    answer->SetList("problems", problems);
    answer->SetString("profile", rules.profile_name);
    callback->Success(ToJson(answer));
    return true;
  }
  if (type == "tools.setRules" && host_) {
    RequestRuleSet set;
    set.paused =
        message->GetType("paused") == VTYPE_BOOL && message->GetBool("paused");
    CefRefPtr<CefListValue> list = message->GetType("rules") == VTYPE_LIST
                                       ? message->GetList("rules")
                                       : nullptr;
    if (!list || list->GetSize() > 500) {
      callback->Failure(kBadRequest, "Invalid request.");
      return true;
    }
    for (std::size_t i = 0; i < list->GetSize(); ++i) {
      CefRefPtr<CefDictionaryValue> item = list->GetType(i) == VTYPE_DICTIONARY
                                               ? list->GetDictionary(i)
                                               : nullptr;
      auto field = [&item](const char* key) {
        return item && item->GetType(key) == VTYPE_STRING
                   ? item->GetString(key).ToString()
                   : std::string();
      };
      std::optional<RequestRule::Action> action =
          RequestRuleActionFromName(field("action"));
      if (!item || !action) {
        callback->Failure(kBadRequest, "Invalid request.");
        return true;
      }
      RequestRule rule{
          field("pattern"), *action, field("header"), field("value"),
          item->GetType("enabled") != VTYPE_BOOL || item->GetBool("enabled")};
      if (std::optional<std::string> problem = ValidateRequestRule(rule)) {
        callback->Failure(kFailed,
                          "Rule " + std::to_string(i + 1) + ": " + *problem);
        return true;
      }
      set.rules.push_back(std::move(rule));
    }
    if (std::optional<Error> error = host_->SetRequestRules(std::move(set))) {
      callback->Failure(kFailed, error->message);
    } else {
      callback->Success("");
    }
    return true;
  }
  if (type == "tools.environment") {
    CefRefPtr<CefListValue> presets = CefListValue::Create();
    for (const UserAgentPreset& preset : UserAgentPresets()) {
      CefRefPtr<CefDictionaryValue> item = CefDictionaryValue::Create();
      item->SetString("id", std::string(preset.id));
      item->SetString("label", std::string(preset.label));
      presets->SetDictionary(presets->GetSize(), item);
    }
    CefRefPtr<CefDictionaryValue> answer = CefDictionaryValue::Create();
    answer->SetDictionary("active", EnvironmentJson(channel_->environment()));
    answer->SetList("presets", presets);
    callback->Success(ToJson(answer));
    return true;
  }
  if (type == "tools.setEnvironment") {
    std::optional<TabEnvironment> env = EnvironmentFrom(message);
    if (!env) {
      callback->Failure(kBadRequest, "Invalid request.");
      return true;
    }
    if (std::optional<std::string> problem = TabEnvironmentProblem(*env)) {
      callback->Failure(kFailed, *problem);
      return true;
    }
    channel_->SetEnvironment(std::move(*env),
                             [callback](const std::string& error) {
                               if (error.empty()) {
                                 callback->Success("");
                               } else {
                                 callback->Failure(kFailed, error);
                               }
                             });
    return true;
  }
  if (type == "tools.reloadTab") {
    channel_->ReloadTab();
    callback->Success("");
    return true;
  }
  if (type == "tools.takeUtilityInput") {
    std::optional<ToolsHost::UtilityInput> input =
        host_ ? host_->TakeUtilityInput() : std::nullopt;
    CefRefPtr<CefDictionaryValue> answer = CefDictionaryValue::Create();
    answer->SetString("utility", input ? input->utility : std::string());
    answer->SetString("text", input ? input->text : std::string());
    callback->Success(ToJson(answer));
    return true;
  }
  if (type == "tools.securityCheck") {
    const std::string url = channel_->PageUrl();
    const std::string site = SecurityCheckSite(url);
    const ToolsHost::SecurityCheckConfig config =
        host_ ? host_->SecurityCheck() : ToolsHost::SecurityCheckConfig{};
    SecurityCheckRequests found =
        CollectSecurityCheckRequests(channel_->requests(), url);
    CefRefPtr<CefDictionaryValue> answer = CefDictionaryValue::Create();
    answer->SetString("url", url);
    answer->SetString("site", site);
    if (found.document) {
      answer->SetDictionary("document", WithHeaders(*found.document));
    } else {
      answer->SetNull("document");
    }
    CefRefPtr<CefListValue> site_requests = CefListValue::Create();
    std::size_t index = 0;
    for (const RecordedRequest* entry : found.site_requests) {
      site_requests->SetDictionary(index++, WithHeaders(*entry));
    }
    answer->SetList("siteRequests", site_requests);
    CefRefPtr<CefListValue> page_requests = CefListValue::Create();
    index = 0;
    for (const RecordedRequest* entry : found.page_requests) {
      CefRefPtr<CefDictionaryValue> item = CefDictionaryValue::Create();
      item->SetString("url", entry->url);
      item->SetString("type", entry->type);
      item->SetInt("status", entry->status);
      item->SetString("error", entry->error);
      page_requests->SetDictionary(index++, item);
    }
    answer->SetList("pageRequests", page_requests);
    answer->SetString("sessionCookies", config.session_cookies);
    answer->SetString("secretParameters", config.secret_parameters);
    const bool can_hide = !config.profile_directory.empty() && !site.empty();
    CefRefPtr<CefListValue> hidden = CefListValue::Create();
    if (can_hide) {
      HiddenFindings all =
          LoadHiddenFindings(config.profile_directory / kHiddenFindingsFile);
      index = 0;
      for (const std::string& id : all[site]) {
        hidden->SetString(index++, id);
      }
    }
    answer->SetList("hidden", hidden);
    answer->SetBool("canHide", can_hide);
    callback->Success(ToJson(answer));
    return true;
  }
  if (type == "tools.setSecurityHidden") {
    const std::string site = SecurityCheckSite(channel_->PageUrl());
    const ToolsHost::SecurityCheckConfig config =
        host_ ? host_->SecurityCheck() : ToolsHost::SecurityCheckConfig{};
    CefRefPtr<CefListValue> list = message->GetType("ids") == VTYPE_LIST
                                       ? message->GetList("ids")
                                       : nullptr;
    if (!list || list->GetSize() > kMaxHiddenPerSite) {
      callback->Failure(kBadRequest, "Invalid request.");
      return true;
    }
    std::vector<std::string> ids;
    for (std::size_t i = 0; i < list->GetSize(); ++i) {
      std::string id = list->GetType(i) == VTYPE_STRING
                           ? list->GetString(i).ToString()
                           : std::string();
      if (!IsFindingId(id)) {
        callback->Failure(kBadRequest, "Invalid request.");
        return true;
      }
      if (std::ranges::find(ids, id) == ids.end()) {
        ids.push_back(std::move(id));
      }
    }
    if (config.profile_directory.empty() || site.empty()) {
      callback->Failure(kFailed,
                        "Findings can be hidden only for web pages of a "
                        "profile.");
      return true;
    }
    const std::filesystem::path path =
        config.profile_directory / kHiddenFindingsFile;
    HiddenFindings all = LoadHiddenFindings(path);
    if (ids.empty()) {
      all.erase(site);
    } else if (all.size() >= kMaxHiddenSites && !all.contains(site)) {
      callback->Failure(kFailed, "Too many sites have hidden findings.");
      return true;
    } else {
      all[site] = std::move(ids);
    }
    if (std::optional<Error> error = SaveHiddenFindings(path, all)) {
      callback->Failure(kFailed, error->message);
      return true;
    }
    callback->Success("");
    return true;
  }
  callback->Failure(kBadRequest, "Invalid request.");
  return true;
}

}  // namespace brouk
