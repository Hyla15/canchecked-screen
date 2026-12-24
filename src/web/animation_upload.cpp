#include "animation_upload.h"

#include <string>

#include "app/app_state.h"
#include "app/logs.h"
#include "app/psram.h"
#include "dashcore/boot_anim.h"
#include "dashcore/upload_room.h"
#include "http.h"
#include "server.h"
#include "storage/fs_util.h"

namespace web {

bool storeAnimation(httpd_req_t* req, const char* path, const char* what, const char* logName, JsonDocument& answer) {
    const std::string tooLarge = std::string("The ") + what + " is larger than " +
                                 std::to_string(dash::kMaxUploadedAnimBytes / (1024 * 1024)) +
                                 " MB, too large for the dashboard.";
    if (!checkUpload(req, dash::kMaxUploadedAnimBytes, tooLarge.c_str())) return false;
    const size_t len = req->content_len;
    psram::Ptr<uint8_t> buf = psram::alloc<uint8_t>(len);
    if (!buf) {
        sendError(req, "503 Service Unavailable", "Not enough memory right now. Try again in a moment.");
        return false;
    }
    if (!receiveAll(req, buf.get(), len)) return false;
    const dash::Viewport vp = screenViewport();
    dash::BootAnim anim;
    std::string err;
    if (!dash::checkUploadedAnim(buf.get(), len, vp.width(), vp.height(), anim, err)) {
        sendError(req, "400 Bad Request", "The dashboard cannot show this file: " + err + ".");
        return false;
    }
    // Now that it is whole and good: only from here on it may cost a log.
    const logs::RoomChanges changes;
    std::vector<uint32_t> gone;
    if (!logs::makeRoom(len + storage::kSpareBytes, gone)) {
        sendError(req, "507 Insufficient Storage", dash::joined(storage::noRoomMessage(), dash::logsGoneText(gone)));
        return false;
    }
    const std::string dir(path, std::string(path).rfind('/'));
    if (!dir.empty()) storage::makeDirs(dir.c_str());
    const uint32_t startMs = millis();
    if (!storage::writeFileAtomic(path, buf.get(), len)) {
        sendError(req, "500 Internal Server Error", dash::joined(std::string("The ") + what + " could not be saved.", dash::logsGoneText(gone)));
        return false;
    }
    app::logf("[web] %s stored: %ux%u, %u frames, %u bytes in %u ms", logName, unsigned(anim.width),
              unsigned(anim.height), unsigned(anim.frameCount), unsigned(len), unsigned(millis() - startMs));
    answer["ok"] = true;
    answer["size"] = len;
    answer["width"] = anim.width;
    answer["height"] = anim.height;
    answer["frames"] = anim.frameCount;
    answer["frameMs"] = anim.frameMs;
    return true;
}

}  // namespace web
