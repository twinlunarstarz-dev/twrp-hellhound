#ifndef _LAB_MODE_UI_BRIDGE_HPP
#define _LAB_MODE_UI_BRIDGE_HPP

#include <string>
#include <vector>

#include "labd.hpp"
#include "manifest.hpp"

namespace lab {

struct UiFlashRequest {
    std::string target_key;
    std::string source_path;
    std::string source_sha;
    std::string current_sha256;
    std::string pair_current_sha256;
    std::string retype;
    std::string confirm1;
    std::string confirm2;
    std::string img_mode;
    std::string pair_target_key;
    std::vector<std::string> tokens;
    bool allow_destructive;
    bool flash_both_slots;
    UiFlashRequest()
        : img_mode("swap"), allow_destructive(false), flash_both_slots(false) {}
};

void SetUiLabModeEnabled(bool enabled);
bool UiLabModeEnabled();

/* Picker-time fit decision shared by the touch UI and the headless tests:
 * the image extent must fit the target partition. Oversize or empty images
 * are blocked with an actionable reason; a smaller-than-partition image is
 * allowed with a loud warning string. */
struct UiPickerFit {
    bool allowed;
    std::string warning;
    std::string error;
    UiPickerFit() : allowed(false) {}
};
UiPickerFit UiCheckPickerFit(unsigned long long image_bytes, long long partition_bytes,
                             const std::string& target_name);

class UiFlashController {
public:
    explicit UiFlashController(LabdContext& ctx);
    bool Prepare(const UiFlashRequest& request, std::string& error);
    bool Start(std::string& error);
    std::string Poll() const;
    void Cancel();
    std::string last_error() const { return detail_; }
    std::string warning() const { return warning_; }
    std::string status() const { return status_; }

private:
    LabdContext& ctx_;
    UiFlashRequest req_;
    LabItem item_;
    LabItem pair_item_;
    bool prepared_;
    bool has_pair_;
    bool started_;
    bool cancel_requested_;
    std::string batch_id_;
    std::string status_;
    std::string detail_;
    std::string warning_;

    bool StageSource(const std::string& source, const std::string& destination,
                     std::string& sha256, std::string& error);
    bool FillItem(const UiFlashRequest& request, const std::string& target,
                  const std::string& staged, const std::string& source_sha,
                  long long seq, LabItem& item, std::string& error);
    void Finish(const std::string& status, const std::string& verdict,
                const std::string& detail);
};

bool UiFlash(LabdContext& ctx, const UiFlashRequest& request, std::string& error);

}

#endif
