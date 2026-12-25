#include "gs_upload_diagnostics.h"
#include <cstdlib>
#include <sstream>
#include <string>

int main() {
    using namespace drakengard;
    auto check = [](bool value) { if (!value) std::abort(); };
    check(gsUploadUnknownExtent(0, 0, 0, 1));
    check(gsUploadUnknownExtent(0, 0, 1, 0));
    check(gsUploadUnknownExtent(UINT32_MAX, 0, 2, 1));
    check(!gsUploadUnknownExtent(UINT32_MAX, 0, 1, 1));
    check(gsUploadPossiblePixels(0, 7, 9) == 1);
    check(gsUploadPossiblePixels(1, 8, 2) == 2);
    check(gsUploadPossiblePixels(20, 3, 5) == 5);
    check(gsUploadPossiblePixels(36, 1, 1) == 1);
    check(gsUploadPossiblePixels(2, 1, 9) == 0);
    check(gsUploadPossiblePixels(63, 100, 9) == 0);
    check(gsUploadReadModifyWrite(1)); check(gsUploadReadModifyWrite(49)); check(gsUploadReadModifyWrite(20));
    check(gsUploadReadModifyWrite(36)); check(gsUploadReadModifyWrite(44));
    check(!gsUploadReadModifyWrite(0)); check(!gsUploadReadModifyWrite(2)); check(!gsUploadReadModifyWrite(10));
    check(!gsUploadReadModifyWrite(19)); check(!gsUploadReadModifyWrite(27)); check(!gsUploadReadModifyWrite(48));
    check(!gsUploadReadModifyWrite(50)); check(!gsUploadReadModifyWrite(58));
    GsUploadDiagnostics diag;
    GsUploadDiagnostics::Pages upload, reads, writes, legacy;
    GsUploadDiagnostics::Access noAccess;
    upload.set(3); reads.set(3); writes.set(3); legacy.set(3);
    diag.observe(true, 0, upload, reads, writes, noAccess, legacy, true, upload, true);
    diag.observe(false, 8, upload, reads, writes, noAccess, legacy, true, upload, true);
    writes.reset();
    diag.observe(false, 4, upload, reads, writes, noAccess, legacy, false, upload, true);
    reads.reset();
    GsUploadDiagnostics::Pages empty;
    diag.observe(false, 2, upload, reads, writes, noAccess, legacy, false, empty, true);
    check(diag.counts.calls == 4 && diag.counts.noops == 1 && diag.counts.pixels == 14);
    check(diag.counts.noopPending == 1);
    check(diag.counts.war == 2 && diag.counts.waw == 1 && diag.counts.raw == 1);
    check(diag.counts.warPixels == 12 && diag.counts.wawPixels == 8 && diag.counts.rawPixels == 8);
    check(diag.counts.combined == 1 && diag.counts.conservativeOnly == 1);
    check(diag.counts.fragmentPending == 2 && diag.counts.removedPending == 1 && diag.counts.removedWar == 0);
    std::ostringstream out;
    diag.report(out);
    check(out.str().find("war_candidates=2") != std::string::npos && diag.counts.calls == 0);
    GsUploadDiagnostics classes;
    GsUploadDiagnostics::Pages cUpload; cUpload.set(7);
    GsUploadDiagnostics::Access access;
    access.framebufferRead.set(7);
    GsUploadDiagnostics::Pages none;
    classes.observe(false, 10, cUpload, cUpload, none, access, none, false, cUpload, true);
    check(classes.counts.warFbRead == 1 && classes.counts.warFbWrite == 0 &&
          classes.counts.warDepth == 0 && classes.counts.warTexRead == 0);
}
