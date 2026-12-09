/*
** Command & Conquer Renegade(tm) - non-Windows port.
** Licensed under the GNU GPL v3, same as the rest of the code base.
**
** IMEManager without the Windows Input Method Manager. Create() returns NULL, which the
** game already handles (no IME installed): WWUIInputClass then takes WM_KEYDOWN/WM_CHAR
** directly. The methods exist only so the callers link.
*/
#include "IMEManager.h"

namespace IME {

IMEManager *IMEManager::Create(HWND) { return NULL; }

IMEManager::IMEManager()
    : mHWND(NULL), mDefaultHIMC(NULL), mHIMC(NULL), mDisabledHIMC(NULL), mDisableCount(0), mLangID(0), mCodePage(0),
      mIMEProperties(0), mHilite(false), mStartCandListFrom1(false), mOSCanUnicode(true), mUseUnicode(true),
      mInComposition(false), mCompositionCursorPos(0) {
  mCompositionString[0] = 0;
  mReadingString[0] = 0;
  mResultString[0] = 0;
}

IMEManager::~IMEManager() {}

void IMEManager::Activate(void) {}
void IMEManager::Deactivate(void) {}
bool IMEManager::IsActive(void) const { return false; }
void IMEManager::Disable(void) { ++mDisableCount; }
void IMEManager::Enable(void) {
  if (mDisableCount > 0) --mDisableCount;
}
bool IMEManager::IsDisabled(void) const { return mDisableCount > 0; }

void IMEManager::GetTargetClause(unsigned long &start, unsigned long &end) { start = end = 0; }
bool IMEManager::GetCompositionFont(LPLOGFONT) { return false; }
unsigned long IMEManager::GetGuideline(wchar_t *outString, int length) {
  if (outString && length > 0) outString[0] = 0;
  return GL_LEVEL_NOGUIDELINE;
}

bool IMEManager::ProcessMessage(HWND, UINT, WPARAM, LPARAM, LRESULT &) { return false; }

} // namespace IME
