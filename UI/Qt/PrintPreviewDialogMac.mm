/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/PrintPreviewDialog.h>
#include <UI/Qt/StringUtils.h>

#include <QMessageBox>
#include <QPointer>
#include <QTemporaryFile>

#import <AppKit/AppKit.h>
#import <PDFKit/PDFKit.h>

@interface LadybirdNativePrintSession : NSObject {
@public
    QTemporaryFile m_file;
    QPointer<Ladybird::PrintPreviewDialog> m_preview;
    PDFDocument* m_document;
    NSPrintOperation* m_operation;
}
- (void)printOperationDidRun:(NSPrintOperation*)operation success:(BOOL)success contextInfo:(void*)context;
@end

@implementation LadybirdNativePrintSession
- (void)printOperationDidRun:(NSPrintOperation*)operation success:(BOOL)success contextInfo:(void*)context
{
    Q_UNUSED(operation);
    auto* session = (__bridge_transfer LadybirdNativePrintSession*)context;
    if (success && session->m_preview)
        session->m_preview->accept();
    session->m_operation = nil;
}
@end

namespace Ladybird {

void PrintPreviewDialog::open_print_dialog(int first_page, int last_page)
{
    if ([NSPrintOperation currentOperation])
        return;

    auto show_error = [this] {
        QMessageBox::warning(this, windowTitle(), translate_browser_message("The document could not be printed."sv));
    };

    // Give the system all of the composed sheets so it can preview them and let the user change the page range.
    auto* session = [[LadybirdNativePrintSession alloc] init];
    session->m_preview = this;
    auto& file = session->m_file;
    auto page_count = static_cast<int>(m_page_sizes.size());
    if (!file.open() || !write_pdf(file, 0, page_count - 1) || !file.flush()) {
        show_error();
        return;
    }
    auto* url = [NSURL fileURLWithPath:file.fileName().toNSString()];
    session->m_document = [[PDFDocument alloc] initWithURL:url];
    NSPrintInfo* print_info = [NSPrintInfo.sharedPrintInfo copy];

    constexpr auto css_pixel_to_point = 72.f / Web::css_pixels_per_inch;
    auto paper = placement_for(first_page).paper;
    bool landscape = paper.width() > paper.height();
    print_info.paperSize = NSMakeSize(min(paper.width(), paper.height()) * css_pixel_to_point, max(paper.width(), paper.height()) * css_pixel_to_point);
    print_info.orientation = landscape ? NSPaperOrientationLandscape : NSPaperOrientationPortrait;
    print_info.leftMargin = 0;
    print_info.rightMargin = 0;
    print_info.topMargin = 0;
    print_info.bottomMargin = 0;
    print_info.horizontallyCentered = YES;
    print_info.verticallyCentered = YES;
    print_info.dictionary[NSPrintAllPages] = @(first_page == 0 && last_page == page_count - 1);
    print_info.dictionary[NSPrintFirstPage] = @(first_page + 1);
    print_info.dictionary[NSPrintLastPage] = @(last_page + 1);

    auto* operation = [session->m_document printOperationForPrintInfo:print_info scalingMode:kPDFPrintPageScaleDownToFit autoRotate:NO];
    if (!operation) {
        show_error();
        return;
    }
    operation.jobTitle = translate_browser_message("Printed document"sv).toNSString();
    operation.showsPrintPanel = YES;
    operation.printPanel.options |= NSPrintPanelShowsCopies | NSPrintPanelShowsPageRange | NSPrintPanelShowsPaperSize | NSPrintPanelShowsOrientation | NSPrintPanelShowsPreview;
    auto* view = (__bridge NSView*)reinterpret_cast<void*>(winId());
    session->m_operation = operation;
    [operation runOperationModalForWindow:view.window
                                 delegate:session
                           didRunSelector:@selector(printOperationDidRun:success:contextInfo:)
                              contextInfo:(__bridge_retained void*)session];
}

}
