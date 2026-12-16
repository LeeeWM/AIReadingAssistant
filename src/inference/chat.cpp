#include "inference/chat.h"
#include "core/json.h"
#include "inference/http.h"

namespace reader {
ChatOutcome chatStream(int port, const std::string& token, const std::string& body,
                       std::atomic<bool>& abort, const ChatCallbacks& callbacks) {
    ChatOutcome out;
    bool sawDone = false, serverError = false, first = true;
    const auto result = http::postSse(port, L"/v1/chat/completions", body, token, abort,
        [&](const std::string& event) {
            if (event == "[DONE]") { sawDone = true; return; }
            const auto parsed = json::parse(event);
            if (!parsed || !parsed->isObject()) return;
            if (const auto* error = parsed->find("error"); error && !error->isNull()) {
                serverError = true;
                if (const auto* message = error->find("message"); message && message->isString())
                    out.detail = message->string;
                return;
            }
            if (const auto* type = parsed->find("type"); type && type->isString() && type->string == "error") {
                serverError = true;
                return;
            }
            if (const auto* choices = parsed->find("choices"); choices && choices->isArray()) {
                if (const auto* choice = choices->at(0)) {
                    if (const auto* delta = choice->find("delta")) {
                        if (const auto* reasoning = delta->find("reasoning_content");
                            reasoning && reasoning->isString() && !reasoning->string.empty())
                            out.reasoningSeen = true;
                        if (const auto* reasoning = delta->find("reasoning");
                            reasoning && reasoning->isString() && !reasoning->string.empty())
                            out.reasoningSeen = true;
                        if (const auto* content = delta->find("content");
                            content && content->isString() && !content->string.empty()) {
                            if (first) { first = false; if (callbacks.onFirstDelta) callbacks.onFirstDelta(); }
                            if (callbacks.onDelta) callbacks.onDelta(content->string);
                        }
                    }
                    if (const auto* finish = choice->find("finish_reason"); finish && finish->isString())
                        out.finishReason = finish->string;
                }
            }
            if (const auto* usage = parsed->find("usage"); usage && usage->isObject()) {
                if (const auto* tokens = usage->find("completion_tokens"); tokens && tokens->isNumber())
                    out.outputTokens = static_cast<long long>(tokens->number);
                if (const auto* details = usage->find("completion_tokens_details"); details && details->isObject()) {
                    if (const auto* reasoning = details->find("reasoning_tokens");
                        reasoning && reasoning->isNumber() && reasoning->number > 0)
                        out.reasoningSeen = true;
                }
            }
        });
    out.httpStatus = result.status;
    if (result.cancelled) { out.status = ChatOutcome::Status::Cancelled; return out; }
    if (!result.responded) { out.status = ChatOutcome::Status::NetworkError; out.detail = result.error; return out; }
    if (result.status != 200) {
        out.status = ChatOutcome::Status::HttpError;
        if (out.detail.empty()) out.detail = result.error;
        return out;
    }
    if (serverError) { out.status = ChatOutcome::Status::ServerError; return out; }
    if (!result.ended) { out.status = ChatOutcome::Status::NetworkError; out.detail = result.error; return out; }
    if (!sawDone && out.finishReason.empty()) { out.status = ChatOutcome::Status::NetworkError; out.detail = "stream"; return out; }
    out.status = out.finishReason == "length" ? ChatOutcome::Status::Length : ChatOutcome::Status::Ok;
    return out;
}
} // namespace reader
