#include "SceTypes.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include "prx/libSceMsgDialog/include/MsgDialogRequest.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>

extern "C" int APS5_VABI sceMsgDialogGetResult(MsgDialogResult* result) {
    MsgDialog::Choice choice;
    const int status = MsgDialogResultStatus(choice);
    if (status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (result == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (status != COMMON_DIALOG_STATUS_FINISHED) return COMMON_DIALOG_ERROR_NOT_FINISHED;
    MsgDialogResult value{};
    if (choice.index == 1 && (choice.buttonType == MsgDialog::ButtonTypeOkCancel ||
                              choice.buttonType == MsgDialog::ButtonTypeOkCancelFocusCancel)) {
        value.result = COMMON_DIALOG_RESULT_USER_CANCELED;
    } else {
        value.button_id = MsgDialog::ButtonIdOf(choice.index);
    }
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(result, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(__func__);
    return 0;
}
