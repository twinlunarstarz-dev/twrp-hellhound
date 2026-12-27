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

/* Source inspection run at file-selection time (card E3.2), BEFORE any target
 * is chosen: the same structural validators the flash pipeline applies (magic
 * and header geometry, size sanity, the appended-DTB class check for boot
 * images; sparse inputs are accepted here and converted at stage time).
 * Refusals carry a plain-English reason string. */
struct UiSourceCheck {
    bool accepted;
    bool boot_class;
    bool sparse;
    unsigned long long bytes;
    std::string info;
    std::string error;
    UiSourceCheck() : accepted(false), boot_class(false), sparse(false), bytes(0) {}
};
UiSourceCheck UiCheckSelectedSource(const std::string& path);

/* Picker-time fit decision for a selected target key resolved against the
 * partition layout TSV. Unknown / hard-excluded targets are refused with a
 * reason; oversize or empty images are blocked; smaller images warn. */
UiPickerFit UiCheckPickerTarget(const std::string& layout_path,
                                const std::string& target_key,
                                unsigned long long image_bytes);

std::string UiFormatBytes(unsigned long long bytes);

/* Confirmation slider label: exact partition (name + key) and a sha256
 * preview of the staged source. */
std::string UiSliderLabel(const std::string& target_key,
                          const std::string& partition_name,
                          const std::string& source_sha);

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
    std::string target_key() const { return item_.img_target; }
    std::string source_sha() const { return item_.sha256; }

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
