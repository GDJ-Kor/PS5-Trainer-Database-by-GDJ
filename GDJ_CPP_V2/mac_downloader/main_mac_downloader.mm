// GDJ PS5 Trainer Downloader V2.0 for macOS (Native Objective-C++ / Cocoa AppKit + C++20 Core)
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>

#include "../common/json.hpp"
#include "../common/mc4_parser.hpp"
#include "../common/platform_net.hpp"
#include "../common/trainer_common.hpp"

#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace gdj;

static NSColor* HexColor(uint32_t rgb, CGFloat alpha = 1.0) {
    return [NSColor colorWithSRGBRed:((rgb >> 16) & 0xFF) / 255.0
                              green:((rgb >> 8) & 0xFF) / 255.0
                               blue:(rgb & 0xFF) / 255.0
                              alpha:alpha];
}

static bool IsIntelMac() {
    struct utsname u{};
    if (uname(&u) == 0) {
        std::string m = u.machine;
        return m == "x86_64" || m == "i386";
    }
    return false;
}

static std::string GetMacDataDir() {
    NSArray* paths = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES);
    NSString* base = paths.firstObject ?: [@"~/Library/Application Support" stringByExpandingTildeInPath];
    std::string dir = std::string([base UTF8String]) + "/GDJ_PS5_Trainer_Downloader";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return dir;
}

static std::string GetDefaultSaveDir() {
    NSArray* paths = NSSearchPathForDirectoriesInDomains(NSDownloadsDirectory, NSUserDomainMask, YES);
    NSString* dl = paths.firstObject ?: [@"~/Downloads" stringByExpandingTildeInPath];
    return std::string([dl UTF8String]) + "/GDJ_PS5_Trainers";
}

// === 치트 목록 팝업 컨트롤러 ===
@interface CheatPopupController : NSWindowController
@property (nonatomic, strong) NSTextField* subLabel;
@property (nonatomic, strong) NSTextView* textView;
@property (nonatomic, assign) std::string filename;
@property (nonatomic, assign) std::string remotePath;
@property (nonatomic, copy) void (^onDownload)(std::string fn, std::string rp);
@end

@implementation CheatPopupController
- (instancetype)initWithItem:(const TrainerCatalogItem&)item
                      cached:(const std::vector<std::string>*)cached
                  onDownload:(void (^)(std::string, std::string))dlBlock {
    NSRect rc = NSMakeRect(0, 0, 640, 560);
    NSWindow* win = [[NSWindow alloc] initWithContentRect:rc
                                                styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable)
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    std::string disp = (!item.game_ko.empty() && item.game_ko != "-") ? item.game_ko : item.game_en;
    [win setTitle:[NSString stringWithUTF8String:("치트 목록 — " + disp).c_str()]];
    [win setAppearance:[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua]];
    [win center];

    self = [super initWithWindow:win];
    if (!self) return nil;
    self.filename = item.filename;
    self.remotePath = item.remote_path;
    self.onDownload = dlBlock;

    NSView* content = win.contentView;
    content.wantsLayer = YES;
    content.layer.backgroundColor = HexColor(0x0d1117).CGColor;

    NSView* hdr = [[NSView alloc] initWithFrame:NSMakeRect(0, 492, 640, 68)];
    hdr.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin;
    hdr.wantsLayer = YES;
    hdr.layer.backgroundColor = HexColor(0x161b22).CGColor;
    [content addSubview:hdr];

    NSTextField* titleLbl = [NSTextField labelWithString:[NSString stringWithUTF8String:disp.c_str()]];
    titleLbl.frame = NSMakeRect(16, 34, 608, 24);
    titleLbl.font = [NSFont boldSystemFontOfSize:16];
    titleLbl.textColor = HexColor(0x58a6ff);
    titleLbl.autoresizingMask = NSViewWidthSizable;
    [hdr addSubview:titleLbl];

    std::string sub = item.title_id + " · v" + item.version + " · " + item.filename;
    self.subLabel = [NSTextField labelWithString:[NSString stringWithUTF8String:sub.c_str()]];
    self.subLabel.frame = NSMakeRect(16, 10, 608, 18);
    self.subLabel.font = [NSFont monospacedSystemFontOfSize:12 weight:NSFontWeightRegular];
    self.subLabel.textColor = HexColor(0x8b949e);
    self.subLabel.autoresizingMask = NSViewWidthSizable;
    [hdr addSubview:self.subLabel];

    NSScrollView* scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(16, 56, 608, 424)];
    scroll.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    scroll.hasVerticalScroller = YES;
    scroll.borderType = NSLineBorder;

    self.textView = [[NSTextView alloc] initWithFrame:scroll.bounds];
    self.textView.editable = NO;
    self.textView.backgroundColor = HexColor(0x010409);
    self.textView.textColor = HexColor(0xe6edf3);
    self.textView.font = [NSFont systemFontOfSize:13];
    self.textView.textContainerInset = NSMakeSize(10, 10);
    scroll.documentView = self.textView;
    [content addSubview:scroll];

    NSButton* dlBtn = [NSButton buttonWithTitle:@"⬇ 이 파일 바로 다운로드" target:self action:@selector(clickDownload)];
    dlBtn.frame = NSMakeRect(16, 12, 210, 34);
    dlBtn.bezelStyle = NSBezelStyleRounded;
    dlBtn.keyEquivalent = @"\r";
    [content addSubview:dlBtn];

    NSButton* closeBtn = [NSButton buttonWithTitle:@"닫기" target:win action:@selector(close)];
    closeBtn.frame = NSMakeRect(534, 12, 90, 34);
    closeBtn.bezelStyle = NSBezelStyleRounded;
    closeBtn.autoresizingMask = NSViewMinXMargin;
    [content addSubview:closeBtn];

    if (cached && !cached->empty()) {
        [self renderTitles:*cached titleId:item.title_id version:item.version];
    } else {
        [self.textView setString:@"GitHub에서 트레이너 파일을 불러와 치트 제목을 추출하는 중..."];
        TrainerCatalogItem itemCopy = item;
        __weak CheatPopupController* weakSelf = self;
        std::thread([itemCopy, weakSelf]() {
            std::vector<std::string> titles;
            try {
                std::string url = raw_base_url() + "/" + url_encode_path(get_remote_path_for_item(itemCopy.filename, itemCopy.remote_path));
                auto raw = fetch_url_bytes(url, 15);
                titles = parse_trainer_bytes(raw, itemCopy.filename).cheat_titles;
            } catch (const std::exception& e) {
                titles.push_back(std::string("불러오기 오류: ") + e.what());
            }
            dispatch_async(dispatch_get_main_queue(), ^{
                CheatPopupController* strongSelf = weakSelf;
                if (!strongSelf) return;
                [strongSelf renderTitles:titles titleId:itemCopy.title_id version:itemCopy.version];
            });
        }).detach();
    }
    return self;
}

- (void)renderTitles:(const std::vector<std::string>&)titles titleId:(const std::string&)tid version:(const std::string&)ver {
    if (titles.empty()) {
        [self.textView setString:@"치트 제목을 불러오지 못했습니다."];
        return;
    }
    std::string sub = tid + " · v" + ver + " · 총 " + std::to_string(titles.size()) + "개 치트";
    self.subLabel.stringValue = [NSString stringWithUTF8String:sub.c_str()];
    std::ostringstream oss;
    for (size_t i = 0; i < titles.size(); ++i) {
        char num[16];
        std::snprintf(num, sizeof(num), "%02zu. ", i + 1);
        oss << num << titles[i] << "\n";
    }
    [self.textView setString:[NSString stringWithUTF8String:oss.str().c_str()]];
}

- (void)clickDownload {
    if (self.onDownload) self.onDownload(self.filename, self.remotePath);
}
@end

// === 메인 애플리케이션 델리게이트 ===
@interface AppDelegate : NSObject <NSApplicationDelegate, NSTableViewDataSource, NSTableViewDelegate, NSWindowDelegate> {
    std::vector<TrainerCatalogItem> _catalog;
    std::vector<size_t> _filtered;
    std::set<std::string> _selectedFiles;
    std::vector<std::string> _knownFiles;
    std::map<std::string, std::vector<std::string>> _cheatCache;
    std::map<std::string, NSImage*> _iconCache;
    std::set<std::string> _iconRequested;
    std::atomic<int> _renderGen;
    std::atomic<bool> _isBusy;
    std::string _dataDir;
    std::string _configPath;
    std::string _metaCachePath;
    std::string _iconCacheDir;
    NSMutableArray<CheatPopupController*>* _popups;
}
@property (nonatomic, strong) NSWindow* window;
@property (nonatomic, strong) NSTextField* statsLabel;
@property (nonatomic, strong) NSSearchField* searchField;
@property (nonatomic, strong) NSButton* onlyNewCheck;
@property (nonatomic, strong) NSTextField* selCountLabel;
@property (nonatomic, strong) NSTableView* tableView;
@property (nonatomic, strong) NSTextField* saveDirField;
@property (nonatomic, strong) NSButton* btnDlMac;
@property (nonatomic, strong) NSTextField* ftpIpField;
@property (nonatomic, strong) NSTextField* ftpPortField;
@property (nonatomic, strong) NSTextField* ftpPathField;
@property (nonatomic, strong) NSButton* btnDlFtp;
@property (nonatomic, strong) NSProgressIndicator* progress;
@property (nonatomic, strong) NSTextView* logView;
@end

@implementation AppDelegate

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    _renderGen = 0;
    _isBusy = false;
    _dataDir = GetMacDataDir();
    _configPath = _dataDir + "/downloader_config.json";
    _metaCachePath = _dataDir + "/metadata_cache.json";
    _iconCacheDir = _dataDir + "/icon_cache";
    _popups = [NSMutableArray array];

    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    [self buildMenuBar];
    [self buildMainWindow];
    [self loadConfig];
    [self.window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];

    [self refreshCatalog:nil];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.5 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        [self checkUpdatesSilent:YES];
    });
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
    return YES;
}

- (void)windowWillClose:(NSNotification*)notification {
    [self saveConfig];
    [self saveMetadataCache];
}

- (void)buildMenuBar {
    NSMenu* mainMenu = [[NSMenu alloc] init];
    NSMenuItem* appItem = [[NSMenuItem alloc] init];
    [mainMenu addItem:appItem];
    NSMenu* appMenu = [[NSMenu alloc] init];
    [appMenu addItemWithTitle:@"검색으로 이동" action:@selector(focusSearch:) keyEquivalent:@"f"];
    [appMenu addItemWithTitle:@"목록 새로고침" action:@selector(refreshCatalog:) keyEquivalent:@"r"];
    [appMenu addItem:[NSMenuItem separatorItem]];
    [appMenu addItemWithTitle:@"종료" action:@selector(terminate:) keyEquivalent:@"q"];
    [appItem setSubmenu:appMenu];
    [NSApp setMainMenu:mainMenu];
}

- (void)focusSearch:(id)sender {
    [self.window makeFirstResponder:self.searchField];
}

- (void)buildMainWindow {
    NSRect rc = NSMakeRect(0, 0, 1360, 880);
    self.window = [[NSWindow alloc] initWithContentRect:rc
                                              styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable)
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
    [self.window setTitle:[NSString stringWithUTF8String:(std::string("GDJ PS5 Trainer Downloader v") + CPP_APP_VERSION + " (macOS)").c_str()]];
    [self.window setMinSize:NSMakeSize(960, 680)];
    [self.window setAppearance:[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua]];
    [self.window setDelegate:self];
    [self.window center];

    NSView* root = self.window.contentView;
    root.wantsLayer = YES;
    root.layer.backgroundColor = HexColor(0x080c14).CGColor;

    // 0. 상단 3px PS5 LED 그라데이션 바
    CAGradientLayer* led = [CAGradientLayer layer];
    led.frame = NSMakeRect(0, 877, 1360, 3);
    led.startPoint = CGPointMake(0.0, 0.5);
    led.endPoint = CGPointMake(1.0, 0.5);
    led.colors = @[
        (id)HexColor(0x2f81f7, 0.0).CGColor,
        (id)HexColor(0x2f81f7, 1.0).CGColor,
        (id)HexColor(0x00d4ff, 1.0).CGColor,
        (id)HexColor(0x2f81f7, 1.0).CGColor,
        (id)HexColor(0x2f81f7, 0.0).CGColor
    ];
    led.autoresizingMask = kCALayerWidthSizable | kCALayerMinYMargin;
    [root.layer addSublayer:led];

    // 1. 상단 헤더 (PS5 라운드 그라데이션 배지 + 타이틀)
    NSView* logoBadge = [[NSView alloc] initWithFrame:NSMakeRect(16, 834, 38, 34)];
    logoBadge.autoresizingMask = NSViewMinYMargin;
    logoBadge.wantsLayer = YES;
    logoBadge.layer.cornerRadius = 10;
    logoBadge.layer.masksToBounds = YES;
    CAGradientLayer* logoGrad = [CAGradientLayer layer];
    logoGrad.frame = logoBadge.bounds;
    logoGrad.colors = @[(id)HexColor(0x2f81f7).CGColor, (id)HexColor(0x00d4ff).CGColor];
    [logoBadge.layer addSublayer:logoGrad];
    NSTextField* logoTxt = [NSTextField labelWithString:@"PS5"];
    logoTxt.frame = NSMakeRect(0, 7, 38, 20);
    logoTxt.alignment = NSTextAlignmentCenter;
    logoTxt.font = [NSFont boldSystemFontOfSize:12];
    logoTxt.textColor = [NSColor whiteColor];
    [logoBadge addSubview:logoTxt];
    [root addSubview:logoBadge];

    NSTextField* titleLbl = [NSTextField labelWithString:[NSString stringWithUTF8String:(std::string("GDJ PS5 Trainer 다운로더 v") + CPP_APP_VERSION + " (Mac)").c_str()]];
    titleLbl.frame = NSMakeRect(62, 838, 400, 28);
    titleLbl.font = [NSFont boldSystemFontOfSize:19];
    titleLbl.textColor = HexColor(0x00d4ff);
    titleLbl.autoresizingMask = NSViewMinYMargin;
    [root addSubview:titleLbl];

    self.statsLabel = [NSTextField labelWithString:@"목록 불러오는 중..."];
    self.statsLabel.frame = NSMakeRect(468, 840, 440, 20);
    self.statsLabel.font = [NSFont systemFontOfSize:12];
    self.statsLabel.textColor = HexColor(0x8b9bb4);
    self.statsLabel.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin;
    [root addSubview:self.statsLabel];

    NSButton* btnRepo = [NSButton buttonWithTitle:@"🌐 GitHub 저장소" target:self action:@selector(openRepo:)];
    btnRepo.frame = NSMakeRect(1204, 836, 140, 30);
    btnRepo.autoresizingMask = NSViewMinXMargin | NSViewMinYMargin;
    [root addSubview:btnRepo];

    NSButton* btnUpd = [NSButton buttonWithTitle:@"⬆ 업데이트 확인" target:self action:@selector(checkUpdatesManual:)];
    btnUpd.frame = NSMakeRect(1058, 836, 140, 30);
    btnUpd.autoresizingMask = NSViewMinXMargin | NSViewMinYMargin;
    [root addSubview:btnUpd];

    NSButton* btnRef = [NSButton buttonWithTitle:@"🔄 목록 새로고침" target:self action:@selector(refreshCatalog:)];
    btnRef.frame = NSMakeRect(912, 836, 140, 30);
    btnRef.autoresizingMask = NSViewMinXMargin | NSViewMinYMargin;
    [root addSubview:btnRef];

    // 2. 검색 카드 (라운드 12px)
    NSView* searchCard = [[NSView alloc] initWithFrame:NSMakeRect(16, 782, 1328, 44)];
    searchCard.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin;
    searchCard.wantsLayer = YES;
    searchCard.layer.backgroundColor = HexColor(0x0f1623).CGColor;
    searchCard.layer.borderColor = HexColor(0x243452).CGColor;
    searchCard.layer.borderWidth = 1;
    searchCard.layer.cornerRadius = 12;
    [root addSubview:searchCard];

    NSTextField* searchLbl = [NSTextField labelWithString:@"🔍 게임 검색:"];
    searchLbl.frame = NSMakeRect(12, 12, 92, 20);
    searchLbl.font = [NSFont boldSystemFontOfSize:12];
    searchLbl.textColor = HexColor(0xe6edf3);
    [searchCard addSubview:searchLbl];

    self.searchField = [[NSSearchField alloc] initWithFrame:NSMakeRect(108, 8, 300, 28)];
    self.searchField.target = self;
    self.searchField.action = @selector(onSearchChanged:);
    [searchCard addSubview:self.searchField];

    self.onlyNewCheck = [NSButton checkboxWithTitle:@"NEW만 보기" target:self action:@selector(onSearchChanged:)];
    self.onlyNewCheck.frame = NSMakeRect(420, 11, 110, 22);
    [searchCard addSubview:self.onlyNewCheck];

    NSButton* btnSelAll = [NSButton buttonWithTitle:@"현재 목록 전체 선택" target:self action:@selector(selectAllVisible:)];
    btnSelAll.frame = NSMakeRect(536, 8, 150, 28);
    [searchCard addSubview:btnSelAll];

    NSButton* btnDesel = [NSButton buttonWithTitle:@"선택 해제" target:self action:@selector(deselectAll:)];
    btnDesel.frame = NSMakeRect(692, 8, 92, 28);
    [searchCard addSubview:btnDesel];

    self.selCountLabel = [NSTextField labelWithString:@"선택됨: 0개"];
    self.selCountLabel.frame = NSMakeRect(1180, 12, 134, 20);
    self.selCountLabel.alignment = NSTextAlignmentRight;
    self.selCountLabel.font = [NSFont boldSystemFontOfSize:12];
    self.selCountLabel.textColor = HexColor(0x58a6ff);
    self.selCountLabel.autoresizingMask = NSViewMinXMargin;
    [searchCard addSubview:self.selCountLabel];

    // 3. 테이블 뷰
    NSScrollView* scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(16, 266, 1328, 506)];
    scroll.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    scroll.hasVerticalScroller = YES;
    scroll.borderType = NSLineBorder;

    self.tableView = [[NSTableView alloc] initWithFrame:scroll.bounds];
    self.tableView.dataSource = self;
    self.tableView.delegate = self;
    self.tableView.rowHeight = 68;
    self.tableView.backgroundColor = HexColor(0x0d1117);
    self.tableView.gridStyleMask = NSTableViewSolidHorizontalGridLineMask | NSTableViewSolidVerticalGridLineMask;
    self.tableView.gridColor = HexColor(0x30363d);
    self.tableView.usesAlternatingRowBackgroundColors = NO;

    struct ColSpec { const char* cid; const char* title; CGFloat width; };
    ColSpec cols[8] = {
        {"sel", "선택", 46},
        {"icon", "아이콘", 64},
        {"en", "Game (EN)", 275},
        {"ko", "게임 (한글)", 255},
        {"tid", "Title ID", 122},
        {"ver", "Version", 118},
        {"cheats", "Cheats (클릭)", 102},
        {"file", "File (클릭 다운로드)", 295},
    };
    for (int i = 0; i < 8; ++i) {
        NSTableColumn* col = [[NSTableColumn alloc] initWithIdentifier:[NSString stringWithUTF8String:cols[i].cid]];
        col.title = [NSString stringWithUTF8String:cols[i].title];
        col.width = cols[i].width;
        [self.tableView addTableColumn:col];
    }
    scroll.documentView = self.tableView;
    [root addSubview:scroll];

    // 4. 하단 탭뷰 (Mac 저장 / PS5 FTP)
    NSTabView* tabView = [[NSTabView alloc] initWithFrame:NSMakeRect(16, 162, 1328, 96)];
    tabView.autoresizingMask = NSViewWidthSizable | NSViewMaxYMargin;
    [root addSubview:tabView];

    // Tab 1: Mac 폴더 저장
    NSTabViewItem* tabMac = [[NSTabViewItem alloc] initWithIdentifier:@"mac"];
    tabMac.label = @"💾 Mac 폴더에 저장";
    NSView* vMac = tabMac.view;

    NSTextField* lblDir = [NSTextField labelWithString:@"저장 폴더:"];
    lblDir.frame = NSMakeRect(12, 20, 76, 20);
    [vMac addSubview:lblDir];

    self.saveDirField = [[NSTextField alloc] initWithFrame:NSMakeRect(92, 16, 620, 26)];
    self.saveDirField.stringValue = [NSString stringWithUTF8String:GetDefaultSaveDir().c_str()];
    self.saveDirField.autoresizingMask = NSViewWidthSizable;
    [vMac addSubview:self.saveDirField];

    NSButton* btnBrowse = [NSButton buttonWithTitle:@"찾아보기" target:self action:@selector(chooseSaveDir:)];
    btnBrowse.frame = NSMakeRect(720, 14, 90, 30);
    btnBrowse.autoresizingMask = NSViewMinXMargin;
    [vMac addSubview:btnBrowse];

    NSButton* btnOpen = [NSButton buttonWithTitle:@"폴더 열기" target:self action:@selector(openSaveDir:)];
    btnOpen.frame = NSMakeRect(816, 14, 90, 30);
    btnOpen.autoresizingMask = NSViewMinXMargin;
    [vMac addSubview:btnOpen];

    self.btnDlMac = [NSButton buttonWithTitle:@"⬇ 선택한 트레이너 Mac으로 다운로드" target:self action:@selector(downloadToMac:)];
    self.btnDlMac.frame = NSMakeRect(1038, 12, 270, 34);
    self.btnDlMac.bezelStyle = NSBezelStyleRounded;
    self.btnDlMac.autoresizingMask = NSViewMinXMargin;
    [vMac addSubview:self.btnDlMac];
    [tabView addTabViewItem:tabMac];

    // Tab 2: PS5 FTP
    NSTabViewItem* tabFtp = [[NSTabViewItem alloc] initWithIdentifier:@"ftp"];
    tabFtp.label = @"📡 PS5 FTP 바로 전송";
    NSView* vFtp = tabFtp.view;

    NSTextField* lblIp = [NSTextField labelWithString:@"PS5 IP:"];
    lblIp.frame = NSMakeRect(12, 20, 54, 20);
    [vFtp addSubview:lblIp];
    self.ftpIpField = [[NSTextField alloc] initWithFrame:NSMakeRect(70, 16, 145, 26)];
    self.ftpIpField.stringValue = @"192.168.0.100";
    [vFtp addSubview:self.ftpIpField];

    NSTextField* lblPort = [NSTextField labelWithString:@"포트:"];
    lblPort.frame = NSMakeRect(225, 20, 38, 20);
    [vFtp addSubview:lblPort];
    self.ftpPortField = [[NSTextField alloc] initWithFrame:NSMakeRect(266, 16, 68, 26)];
    self.ftpPortField.stringValue = @"2121";
    [vFtp addSubview:self.ftpPortField];

    NSTextField* lblFtpPath = [NSTextField labelWithString:@"PS5 저장 경로:"];
    lblFtpPath.frame = NSMakeRect(344, 20, 96, 20);
    [vFtp addSubview:lblFtpPath];
    self.ftpPathField = [[NSTextField alloc] initWithFrame:NSMakeRect(444, 16, 480, 26)];
    self.ftpPathField.stringValue = @"/data/etaHEN/cheats/mc4/";
    self.ftpPathField.autoresizingMask = NSViewWidthSizable;
    [vFtp addSubview:self.ftpPathField];

    NSButton* btnTest = [NSButton buttonWithTitle:@"연결 테스트" target:self action:@selector(testFtp:)];
    btnTest.frame = NSMakeRect(934, 14, 100, 30);
    btnTest.autoresizingMask = NSViewMinXMargin;
    [vFtp addSubview:btnTest];

    self.btnDlFtp = [NSButton buttonWithTitle:@"📤 선택 항목 PS5 FTP 전송" target:self action:@selector(sendViaFtp:)];
    self.btnDlFtp.frame = NSMakeRect(1044, 12, 264, 34);
    self.btnDlFtp.autoresizingMask = NSViewMinXMargin;
    [vFtp addSubview:self.btnDlFtp];
    [tabView addTabViewItem:tabFtp];

    // 5. 진행률 & 로그
    self.progress = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(16, 140, 1328, 16)];
    self.progress.indeterminate = NO;
    self.progress.minValue = 0;
    self.progress.maxValue = 100;
    self.progress.autoresizingMask = NSViewWidthSizable | NSViewMaxYMargin;
    [root addSubview:self.progress];

    NSScrollView* logScroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(16, 62, 1328, 72)];
    logScroll.autoresizingMask = NSViewWidthSizable | NSViewMaxYMargin;
    logScroll.hasVerticalScroller = YES;
    self.logView = [[NSTextView alloc] initWithFrame:logScroll.bounds];
    self.logView.editable = NO;
    self.logView.backgroundColor = HexColor(0x010409);
    self.logView.textColor = HexColor(0xc9d1d9);
    self.logView.font = [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular];
    logScroll.documentView = self.logView;
    [root addSubview:logScroll];

    // 6. 하단 페이로드 권장 배너 (PS5 블루 글로우 라운드 카드)
    NSView* banner = [[NSView alloc] initWithFrame:NSMakeRect(16, 12, 1328, 42)];
    banner.autoresizingMask = NSViewWidthSizable | NSViewMaxYMargin;
    banner.wantsLayer = YES;
    banner.layer.backgroundColor = HexColor(0x122444).CGColor;
    banner.layer.borderColor = HexColor(0x2f81f7).CGColor;
    banner.layer.borderWidth = 1;
    banner.layer.cornerRadius = 11;
    [root addSubview:banner];

    NSTextField* bLbl = [NSTextField labelWithString:@"💡 꿀딴지(GDJ) PS5 트레이너 페이로드 설치를 권장드립니다."];
    bLbl.frame = NSMakeRect(16, 11, 700, 20);
    bLbl.font = [NSFont boldSystemFontOfSize:13];
    bLbl.textColor = HexColor(0xe6edf3);
    [banner addSubview:bLbl];

    NSButton* bBtn = [NSButton buttonWithTitle:@"⬇ GDJ_PS5_Trainer_V3.1.elf 바로 다운로드" target:self action:@selector(savePayload:)];
    bBtn.frame = NSMakeRect(1070, 6, 242, 30);
    bBtn.autoresizingMask = NSViewMinXMargin;
    [banner addSubview:bBtn];
}

- (void)appendLog:(const std::string&)msg {
    dispatch_async(dispatch_get_main_queue(), ^{
        NSString* line = [NSString stringWithUTF8String:(msg + "\n").c_str()];
        if (line) {
            NSTextStorage* ts = self.logView.textStorage;
            [ts appendAttributedString:[[NSAttributedString alloc] initWithString:line
                                                                       attributes:@{
                NSForegroundColorAttributeName: HexColor(0xc9d1d9),
                NSFontAttributeName: [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular]
            }]];
            [self.logView scrollRangeToVisible:NSMakeRange(ts.length, 0)];
        }
    });
}

- (void)showAlert:(NSString*)title message:(NSString*)msg style:(NSAlertStyle)style {
    dispatch_async(dispatch_get_main_queue(), ^{
        NSAlert* a = [[NSAlert alloc] init];
        a.messageText = title;
        a.informativeText = msg;
        a.alertStyle = style;
        [a runModal];
    });
}

- (void)setBusy:(bool)busy {
    _isBusy = busy;
    dispatch_async(dispatch_get_main_queue(), ^{
        self.btnDlMac.enabled = !busy;
        self.btnDlFtp.enabled = !busy;
    });
}

- (void)loadConfig {
    std::ifstream ifs(_configPath, std::ios::binary);
    if (!ifs) return;
    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    JsonValue cfg;
    if (!JsonValue::parse(raw, cfg) || !cfg.is_object()) return;
    if (!cfg.get_string("save_dir").empty()) self.saveDirField.stringValue = [NSString stringWithUTF8String:cfg.get_string("save_dir").c_str()];
    if (!cfg.get_string("ftp_ip").empty()) self.ftpIpField.stringValue = [NSString stringWithUTF8String:cfg.get_string("ftp_ip").c_str()];
    if (!cfg.get_string("ftp_port").empty()) self.ftpPortField.stringValue = [NSString stringWithUTF8String:cfg.get_string("ftp_port").c_str()];
    if (!cfg.get_string("ftp_path").empty()) self.ftpPathField.stringValue = [NSString stringWithUTF8String:cfg.get_string("ftp_path").c_str()];
    if (cfg.get("known_files").is_array()) {
        _knownFiles.clear();
        for (const auto& v : cfg.get("known_files").as_array()) _knownFiles.push_back(v.as_string());
    }
}

- (void)saveConfig {
    JsonValue cfg = JsonValue::object();
    cfg["save_dir"] = trim_copy([self.saveDirField.stringValue UTF8String] ?: "");
    cfg["ftp_ip"] = trim_copy([self.ftpIpField.stringValue UTF8String] ?: "");
    cfg["ftp_port"] = trim_copy([self.ftpPortField.stringValue UTF8String] ?: "");
    cfg["ftp_path"] = trim_copy([self.ftpPathField.stringValue UTF8String] ?: "");
    JsonArray kf;
    for (const auto& s : _knownFiles) kf.push_back(s);
    cfg["known_files"] = JsonValue(std::move(kf));
    std::ofstream ofs(_configPath, std::ios::binary);
    if (ofs) {
        std::string s = cfg.dump(2);
        ofs.write(s.data(), static_cast<std::streamsize>(s.size()));
    }
}

- (void)updateSelCount {
    self.selCountLabel.stringValue = [NSString stringWithFormat:@"선택됨: %zu개", _selectedFiles.size()];
}

- (void)applyFilter {
    std::string q = to_lower_copy(trim_copy([self.searchField.stringValue UTF8String] ?: ""));
    bool onlyNew = (self.onlyNewCheck.state == NSControlStateValueOn);
    ++_renderGen;
    _filtered.clear();
    for (size_t i = 0; i < _catalog.size(); ++i) {
        const auto& it = _catalog[i];
        if (onlyNew && !it.is_new) continue;
        if (!q.empty()) {
            std::string hay = to_lower_copy(it.game_ko + " " + it.game_en + " " + it.title_id + " " + it.version + " " + it.filename);
            if (hay.find(q) == std::string::npos) continue;
        }
        _filtered.push_back(i);
    }
    [self.tableView reloadData];
    [self updateSelCount];
}

// === 액션 핸들러 ===
- (void)openRepo:(id)sender {
    [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:[NSString stringWithUTF8String:repo_html_url().c_str()]]];
}

- (void)onSearchChanged:(id)sender {
    [self applyFilter];
}

- (void)selectAllVisible:(id)sender {
    for (size_t idx : _filtered) _selectedFiles.insert(_catalog[idx].filename);
    [self.tableView reloadData];
    [self updateSelCount];
}

- (void)deselectAll:(id)sender {
    _selectedFiles.clear();
    [self.tableView reloadData];
    [self updateSelCount];
}

- (void)saveMetadataCache {
    JsonValue root = JsonValue::object();
    for (const auto& it : _catalog) {
        if ((it.game_en.empty() || it.game_en == "-") &&
            (it.game_ko.empty() || it.game_ko == "-") &&
            (it.cheats.empty() || it.cheats == "-")) {
            continue;
        }
        JsonValue m = JsonValue::object();
        m["game_en"] = it.game_en;
        m["game_ko"] = it.game_ko;
        m["cheats"] = it.cheats;
        if (!it.cheat_titles.empty()) {
            JsonArray arr;
            for (const auto& t : it.cheat_titles) arr.push_back(t);
            m["cheat_titles"] = JsonValue(std::move(arr));
        }
        root[to_lower_copy(it.filename)] = std::move(m);
    }
    std::ofstream ofs(_metaCachePath, std::ios::binary);
    if (ofs) {
        std::string s = root.dump(-1);
        ofs.write(s.data(), static_cast<std::streamsize>(s.size()));
    }
}

- (void)startMissingMetadataEnrichment {
    int gen = _renderGen.load();
    std::vector<TrainerCatalogItem> missing;
    for (const auto& it : _catalog) {
        if ((it.game_en.empty() || it.game_en == "-") ||
            (it.game_ko.empty() || it.game_ko == "-") ||
            (it.cheats.empty() || it.cheats == "-")) {
            missing.push_back(it);
        }
    }
    if (missing.empty()) return;
    [self appendLog:"[자동 보완] 누락된 " + std::to_string(missing.size()) + "개 항목의 게임명·치트 수를 자동 추출 중..."];
    std::thread([self, missing, gen]() mutable {
        for (auto& copy : missing) {
            if (gen != self->_renderGen.load()) return;
            if (enrich_trainer_item_from_remote(copy)) {
                TrainerCatalogItem enriched = copy;
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (gen != self->_renderGen.load()) return;
                    for (auto& it : self->_catalog) {
                        if (it.filename == enriched.filename) {
                            it.title_id = enriched.title_id;
                            it.version = enriched.version;
                            it.game_en = enriched.game_en;
                            it.game_ko = enriched.game_ko;
                            it.cheats = enriched.cheats;
                            if (!enriched.cheat_titles.empty()) {
                                it.cheat_titles = enriched.cheat_titles;
                                self->_cheatCache[it.filename] = it.cheat_titles;
                            }
                            break;
                        }
                    }
                    static int mac_enrich_tick = 0;
                    if (++mac_enrich_tick % 5 == 0) [self saveMetadataCache];
                    [self.tableView reloadData];
                });
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            if (gen == self->_renderGen.load()) {
                [self saveMetadataCache];
                [self.tableView reloadData];
            }
        });
    }).detach();
}

- (void)refreshCatalog:(id)sender {
    self.statsLabel.stringValue = @"GitHub에서 최신 목록 불러오는 중...";
    _cheatCache.clear();
    auto knownCopy = _knownFiles;
    std::string mcache = _metaCachePath;
    std::thread([self, knownCopy, mcache]() {
        try {
            auto items = fetch_trainer_catalog(knownCopy, mcache);
            dispatch_async(dispatch_get_main_queue(), ^{
                self->_catalog = std::move(items);
                int newCnt = 0;
                for (const auto& it : self->_catalog) {
                    if (it.is_new) ++newCnt;
                    if (!it.cheat_titles.empty()) self->_cheatCache[it.filename] = it.cheat_titles;
                }
                if (self->_knownFiles.empty() && !self->_catalog.empty()) {
                    for (const auto& it : self->_catalog) self->_knownFiles.push_back(it.filename);
                    [self saveConfig];
                }
                [self appendLog:"[목록] 총 " + std::to_string(self->_catalog.size()) + "개의 트레이너 로드 완료 (신규 NEW: " + std::to_string(newCnt) + "개)"];
                std::string st = "총 " + std::to_string(self->_catalog.size()) + "개 트레이너 · 신규 NEW " + std::to_string(newCnt) + "개 (" + REPO_OWNER + "/" + REPO_NAME + ")";
                self.statsLabel.stringValue = [NSString stringWithUTF8String:st.c_str()];
                [self applyFilter];
                [self startMissingMetadataEnrichment];
            });
        } catch (const std::exception& e) {
            [self appendLog:std::string("[오류] 목록 로드 실패: ") + e.what()];
            dispatch_async(dispatch_get_main_queue(), ^{
                self.statsLabel.stringValue = @"목록 로드 실패 (인터넷 연결 확인)";
            });
        }
    }).detach();
}

- (void)chooseSaveDir:(id)sender {
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.canChooseFiles = NO;
    panel.canChooseDirectories = YES;
    panel.canCreateDirectories = YES;
    panel.prompt = @"선택";
    if ([panel runModal] == NSModalResponseOK && panel.URL) {
        std::string chosen = [panel.URL.path UTF8String];
        self.saveDirField.stringValue = [NSString stringWithUTF8String:chosen.c_str()];
        [self saveConfig];
        [self appendLog:"[설정] 저장 위치가 자동 저장되었습니다: " + chosen];
    }
}

- (void)openSaveDir:(id)sender {
    std::string dir = trim_copy([self.saveDirField.stringValue UTF8String] ?: "");
    if (dir.empty()) dir = GetDefaultSaveDir();
    std::error_code ec;
    fs::create_directories(dir, ec);
    [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:[NSString stringWithUTF8String:dir.c_str()]]];
}

- (void)quickDownloadSingle:(std::string)fname remotePath:(std::string)rpath {
    if (_isBusy) return;
    std::string saveDir = trim_copy([self.saveDirField.stringValue UTF8String] ?: "");
    if (saveDir.empty()) saveDir = GetDefaultSaveDir();
    std::error_code ec;
    fs::create_directories(saveDir, ec);
    [self saveConfig];
    [self setBusy:true];
    self.progress.maxValue = 1;
    self.progress.doubleValue = 0;

    std::string rp = get_remote_path_for_item(fname, rpath);
    std::thread([self, fname, rp, saveDir]() {
        try {
            auto data = fetch_url_bytes(raw_base_url() + "/" + url_encode_path(rp), 20);
            std::string outPath = saveDir + "/" + fname;
            std::ofstream ofs(outPath, std::ios::binary);
            if (!ofs) throw std::runtime_error("파일 저장 실패");
            ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            [self appendLog:"[바로 다운로드] " + fname + " -> " + outPath + " (" + std::to_string(data.size()) + " bytes)"];
            dispatch_async(dispatch_get_main_queue(), ^{ self.progress.doubleValue = 1; });
            [self showAlert:@"다운로드 완료" message:[NSString stringWithUTF8String:(fname + "\n저장 위치: " + outPath).c_str()] style:NSAlertStyleInformational];
        } catch (const std::exception& e) {
            [self appendLog:"[다운로드 실패] " + fname + ": " + e.what()];
            [self showAlert:@"다운로드 실패" message:[NSString stringWithUTF8String:e.what()] style:NSAlertStyleCritical];
        }
        [self setBusy:false];
    }).detach();
}

- (void)downloadToMac:(id)sender {
    if (_isBusy) return;
    if (_selectedFiles.empty()) {
        [self showAlert:@"선택 없음" message:@"다운로드할 트레이너를 먼저 체크하거나, 파일명 링크를 직접 클릭해 주세요." style:NSAlertStyleWarning];
        return;
    }
    std::string saveDir = trim_copy([self.saveDirField.stringValue UTF8String] ?: "");
    if (saveDir.empty()) saveDir = GetDefaultSaveDir();
    std::error_code ec;
    fs::create_directories(saveDir, ec);
    [self saveConfig];

    std::vector<std::pair<std::string, std::string>> targets;
    for (const auto& fn : _selectedFiles) {
        std::string rp;
        for (const auto& it : _catalog) if (it.filename == fn) { rp = it.remote_path; break; }
        targets.emplace_back(fn, rp);
    }

    [self setBusy:true];
    self.progress.maxValue = static_cast<double>(targets.size());
    self.progress.doubleValue = 0;

    std::thread([self, targets, saveDir]() {
        int ok = 0, fail = 0;
        for (size_t i = 0; i < targets.size(); ++i) {
            const auto& [fn, rp] = targets[i];
            try {
                auto data = fetch_url_bytes(raw_base_url() + "/" + url_encode_path(get_remote_path_for_item(fn, rp)), 20);
                std::ofstream ofs(saveDir + "/" + fn, std::ios::binary);
                if (!ofs) throw std::runtime_error("쓰기 실패");
                ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
                ++ok;
                [self appendLog:"[Mac 저장] " + fn + " (" + std::to_string(data.size()) + " bytes)"];
            } catch (const std::exception& e) {
                ++fail;
                [self appendLog:"[실패] " + fn + ": " + e.what()];
            }
            double val = static_cast<double>(i + 1);
            dispatch_async(dispatch_get_main_queue(), ^{ self.progress.doubleValue = val; });
        }
        std::string msg = "Mac 저장 완료: 성공 " + std::to_string(ok) + "개, 실패 " + std::to_string(fail) + "개\n저장 위치: " + saveDir;
        [self appendLog:"=== Mac 저장 완료: 성공 " + std::to_string(ok) + "개, 실패 " + std::to_string(fail) + "개 ==="];
        [self showAlert:@"다운로드 완료" message:[NSString stringWithUTF8String:msg.c_str()] style:NSAlertStyleInformational];
        [self setBusy:false];
    }).detach();
}

- (void)testFtp:(id)sender {
    std::string ip = trim_copy([self.ftpIpField.stringValue UTF8String] ?: "");
    int port = std::atoi([self.ftpPortField.stringValue UTF8String] ?: "0");
    if (port <= 0 || port > 65535) {
        [self showAlert:@"포트 오류" message:@"FTP 포트는 숫자로 입력해 주세요. (예: 2121)" style:NSAlertStyleCritical];
        return;
    }
    [self saveConfig];
    std::thread([self, ip, port]() {
        std::string welcome, err;
        if (ftp_test_connection(ip, port, welcome, err)) {
            [self appendLog:"[FTP 연결 성공] " + ip + ":" + std::to_string(port) + " - " + welcome];
            [self showAlert:@"FTP 연결 성공" message:[NSString stringWithUTF8String:(ip + ":" + std::to_string(port) + " 연결되었습니다.").c_str()] style:NSAlertStyleInformational];
        } else {
            [self appendLog:"[FTP 연결 실패] " + err];
            [self showAlert:@"FTP 연결 실패" message:[NSString stringWithUTF8String:err.c_str()] style:NSAlertStyleCritical];
        }
    }).detach();
}

- (void)sendViaFtp:(id)sender {
    if (_isBusy) return;
    if (_selectedFiles.empty()) {
        [self showAlert:@"선택 없음" message:@"전송할 트레이너를 먼저 체크해 주세요." style:NSAlertStyleWarning];
        return;
    }
    std::string ip = trim_copy([self.ftpIpField.stringValue UTF8String] ?: "");
    int port = std::atoi([self.ftpPortField.stringValue UTF8String] ?: "0");
    std::string rdir = trim_copy([self.ftpPathField.stringValue UTF8String] ?: "");
    if (rdir.empty()) rdir = "/data/etaHEN/cheats/mc4/";
    if (port <= 0 || port > 65535) {
        [self showAlert:@"포트 오류" message:@"FTP 포트는 숫자로 입력해 주세요." style:NSAlertStyleCritical];
        return;
    }
    [self saveConfig];

    std::vector<std::pair<std::string, std::string>> targets;
    for (const auto& fn : _selectedFiles) {
        std::string rp;
        for (const auto& it : _catalog) if (it.filename == fn) { rp = it.remote_path; break; }
        targets.emplace_back(fn, rp);
    }

    [self setBusy:true];
    self.progress.maxValue = static_cast<double>(targets.size());
    self.progress.doubleValue = 0;

    std::thread([self, ip, port, rdir, targets]() {
        [self appendLog:"[FTP] " + ip + ":" + std::to_string(port) + " 접속 중..."];
        std::vector<FtpUploadItem> items;
        int dlFail = 0;
        for (const auto& [fn, rp] : targets) {
            try {
                items.push_back({ fn, fetch_url_bytes(raw_base_url() + "/" + url_encode_path(get_remote_path_for_item(fn, rp)), 20) });
            } catch (const std::exception& e) {
                ++dlFail;
                [self appendLog:"[FTP 준비 실패] " + fn + ": " + e.what()];
            }
        }
        int ok = 0, fail = dlFail;
        std::string fatalErr;
        if (!items.empty()) {
            bool conn = ftp_upload_batch(ip, port, rdir, items, [&](size_t idx, size_t, const std::string& fn, bool iok, const std::string& msg) {
                if (iok) { ++ok; [self appendLog:"[FTP 전송] " + rdir + "/" + fn + " 완료"]; }
                else { ++fail; [self appendLog:"[FTP 실패] " + fn + ": " + msg]; }
                double val = static_cast<double>(idx);
                dispatch_async(dispatch_get_main_queue(), ^{ self.progress.doubleValue = val; });
            }, fatalErr);
            if (!conn) {
                [self appendLog:"[FTP 오류] " + fatalErr];
                [self showAlert:@"FTP 오류" message:[NSString stringWithUTF8String:fatalErr.c_str()] style:NSAlertStyleCritical];
                [self setBusy:false];
                return;
            }
        }
        std::string msg = "PS5 FTP 전송 완료: 성공 " + std::to_string(ok) + "개, 실패 " + std::to_string(fail) + "개";
        [self appendLog:"=== " + msg + " ==="];
        [self showAlert:@"FTP 전송 완료" message:[NSString stringWithUTF8String:msg.c_str()] style:NSAlertStyleInformational];
        [self setBusy:false];
    }).detach();
}

- (void)savePayload:(id)sender {
    if (_isBusy) return;
    std::string saveDir = trim_copy([self.saveDirField.stringValue UTF8String] ?: "");
    if (saveDir.empty()) saveDir = GetDefaultSaveDir();
    std::error_code ec;
    fs::create_directories(saveDir, ec);
    [self saveConfig];

    std::string outPath = saveDir + "/" + PAYLOAD_FILENAME;
    NSString* resElf = [[NSBundle mainBundle] pathForResource:@"GDJ_PS5_Trainer_V3.1" ofType:@"elf"];
    if (!resElf) resElf = [[NSBundle mainBundle] pathForResource:@"PS5_Trainer" ofType:@"elf"];
    if (resElf && fs::is_regular_file([resElf UTF8String], ec)) {
        fs::copy_file([resElf UTF8String], outPath, fs::copy_options::overwrite_existing, ec);
        if (!ec) {
            auto sz = fs::file_size(outPath, ec);
            self.progress.maxValue = 100;
            self.progress.doubleValue = 100;
            [self appendLog:std::string("[페이로드 저장 완료] ") + PAYLOAD_FILENAME + " -> " + outPath];
            std::string m = std::string("꿀딴지(GDJ) PS5_Trainer 페이로드가 저장되었습니다.\n\n파일: ") + PAYLOAD_FILENAME + " (" + std::to_string(sz) + " bytes)\n저장 위치: " + outPath;
            [self showAlert:@"페이로드 저장 완료" message:[NSString stringWithUTF8String:m.c_str()] style:NSAlertStyleInformational];
            return;
        }
    }

    [self setBusy:true];
    self.progress.maxValue = 100;
    self.progress.doubleValue = 0;
    [self appendLog:std::string("[페이로드] GitHub Releases에서 ") + PAYLOAD_FILENAME + "를 다운로드합니다..."];
    std::thread([self, outPath]() {
        std::string url = resolve_remote_payload_url();
        std::string err;
        if (http_download_file(url, outPath, "GDJ-PS5-Trainer-Downloader-Mac/2.0", nullptr, err)) {
            std::error_code ec2;
            auto sz = fs::file_size(outPath, ec2);
            dispatch_async(dispatch_get_main_queue(), ^{ self.progress.doubleValue = 100; });
            [self appendLog:std::string("[페이로드 다운로드 완료] ") + PAYLOAD_FILENAME + " -> " + outPath];
            std::string m = std::string("꿀딴지(GDJ) PS5_Trainer 페이로드가 다운로드되었습니다.\n\n파일: ") + PAYLOAD_FILENAME + " (" + std::to_string(sz) + " bytes)\n저장 위치: " + outPath;
            [self showAlert:@"페이로드 다운로드 완료" message:[NSString stringWithUTF8String:m.c_str()] style:NSAlertStyleInformational];
        } else {
            [self appendLog:"[페이로드 다운로드 실패] " + err];
            [self showAlert:@"페이로드 다운로드 실패" message:[NSString stringWithUTF8String:err.c_str()] style:NSAlertStyleCritical];
        }
        [self setBusy:false];
    }).detach();
}

- (void)checkUpdatesManual:(id)sender { [self checkUpdatesSilent:NO]; }

- (void)checkUpdatesSilent:(BOOL)silent {
    if (!silent) [self appendLog:std::string("[업데이트] GitHub에서 macOS 최신 버전 확인 중... (현재 v") + CPP_APP_VERSION + ")"];
    bool isIntel = IsIntelMac();
    std::thread([self, silent, isIntel]() {
        UpdateReleaseInfo info;
        if (!fetch_latest_mac_downloader_update(isIntel, info)) {
            if (!silent) {
                [self appendLog:"[업데이트] GitHub에 등록된 macOS 다운로더 릴리즈가 아직 없습니다."];
                [self showAlert:@"업데이트 확인"
                        message:[NSString stringWithUTF8String:(std::string("현재 버전: v") + CPP_APP_VERSION + "\n아직 GitHub에 등록된 새 macOS 업데이트가 없습니다.").c_str()]
                          style:NSAlertStyleInformational];
            }
            return;
        }
        auto curT = parse_version_tuple(CPP_APP_VERSION);
        if (compare_version_tuples(info.ver_tuple, curT) > 0) {
            [self appendLog:"[업데이트 발견] 새 버전 v" + info.version + " (현재 v" + CPP_APP_VERSION + ")"];
            dispatch_async(dispatch_get_main_queue(), ^{
                NSAlert* a = [[NSAlert alloc] init];
                a.messageText = @"새 버전 업데이트 안내";
                std::string msg = "새 macOS 버전(v" + info.version + ")이 GitHub에 업데이트되었습니다!\n(현재 버전: v" + CPP_APP_VERSION + ")\n\n지금 다운로드 페이지(또는 DMG)를 열까요?";
                a.informativeText = [NSString stringWithUTF8String:msg.c_str()];
                [a addButtonWithTitle:@"다운로드"];
                [a addButtonWithTitle:@"취소"];
                if ([a runModal] == NSAlertFirstButtonReturn) {
                    std::string u = !info.dmg_url.empty() ? info.dmg_url : (!info.download_url.empty() ? info.download_url : info.release_url);
                    if (!u.empty()) [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:[NSString stringWithUTF8String:u.c_str()]]];
                }
            });
        } else if (!silent) {
            [self appendLog:"[업데이트] 최신 버전입니다."];
            [self showAlert:@"최신 버전"
                    message:[NSString stringWithUTF8String:(std::string("현재 최신 버전(v") + CPP_APP_VERSION + ")을 사용 중입니다.").c_str()]
                      style:NSAlertStyleInformational];
        }
    }).detach();
}

// === NSTableViewDataSource / Delegate ===
- (NSInteger)numberOfRowsInTableView:(NSTableView*)tableView {
    return static_cast<NSInteger>(_filtered.size());
}

- (NSView*)tableView:(NSTableView*)tableView viewForTableColumn:(NSTableColumn*)tableColumn row:(NSInteger)row {
    if (row < 0 || row >= static_cast<NSInteger>(_filtered.size())) return nil;
    const auto& item = _catalog[_filtered[row]];
    NSString* cid = tableColumn.identifier;

    NSView* cell = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, tableColumn.width, 68)];
    cell.wantsLayer = YES;
    uint32_t bg = item.is_new ? 0x12223e : ((row % 2 == 0) ? 0x0f1623 : 0x151e2e);
    cell.layer.backgroundColor = HexColor(bg).CGColor;

    if ([cid isEqualToString:@"sel"]) {
        NSButton* chk = [NSButton checkboxWithTitle:@"" target:self action:@selector(onRowCheckbox:)];
        chk.tag = row;
        chk.state = (_selectedFiles.count(item.filename) > 0) ? NSControlStateValueOn : NSControlStateValueOff;
        chk.frame = NSMakeRect(14, 24, 22, 20);
        [cell addSubview:chk];
    } else if ([cid isEqualToString:@"icon"]) {
        NSImageView* iv = [[NSImageView alloc] initWithFrame:NSMakeRect(8, 10, 48, 48)];
        iv.wantsLayer = YES;
        iv.layer.cornerRadius = 10;
        iv.layer.masksToBounds = YES;
        std::string ck = to_upper_copy(!item.title_id.empty() ? item.title_id : item.filename);
        if (_iconCache.count(ck) && _iconCache[ck] != nil) {
            iv.image = _iconCache[ck];
            iv.imageScaling = NSImageScaleProportionallyUpOrDown;
            [cell addSubview:iv];
        } else {
            bool isPs5 = (item.title_id.rfind("PPSA", 0) == 0);
            NSTextField* badge = [NSTextField labelWithString:(isPs5 ? @"PS5" : @"PS4")];
            badge.frame = NSMakeRect(8, 10, 48, 48);
            badge.alignment = NSTextAlignmentCenter;
            badge.font = [NSFont boldSystemFontOfSize:11];
            badge.textColor = [NSColor whiteColor];
            badge.wantsLayer = YES;
            badge.layer.backgroundColor = HexColor(isPs5 ? 0x2563eb : 0x059669).CGColor;
            badge.layer.cornerRadius = 10;
            [cell addSubview:badge];

            if (!_iconRequested.count(ck)) {
                _iconRequested.insert(ck);
                int gen = _renderGen.load();
                std::string tid = item.title_id, ge = item.game_en, cdir = _iconCacheDir;
                std::thread([self, ck, tid, ge, cdir, gen]() {
                    auto bytes = fetch_official_icon_bytes(tid, ge, { cdir });
                    NSImage* img = nil;
                    if (!bytes.empty()) {
                        NSData* nd = [NSData dataWithBytes:bytes.data() length:bytes.size()];
                        img = [[NSImage alloc] initWithData:nd];
                    }
                    dispatch_async(dispatch_get_main_queue(), ^{
                        if (img) self->_iconCache[ck] = img;
                        if (gen == self->_renderGen.load()) [self.tableView reloadData];
                    });
                }).detach();
            }
        }
    } else if ([cid isEqualToString:@"en"]) {
        CGFloat textY = 8;
        CGFloat textH = 52;
        if (item.is_new) {
            NSTextField* nb = [NSTextField labelWithString:@"NEW"];
            nb.frame = NSMakeRect(8, 44, 40, 17);
            nb.alignment = NSTextAlignmentCenter;
            nb.font = [NSFont boldSystemFontOfSize:10];
            nb.textColor = [NSColor whiteColor];
            nb.wantsLayer = YES;
            nb.layer.backgroundColor = HexColor(0xff3b5c).CGColor;
            nb.layer.cornerRadius = 6;
            [cell addSubview:nb];
            textH = 34;
        }
        NSButton* btn = [NSButton buttonWithTitle:[NSString stringWithUTF8String:item.game_en.c_str()] target:self action:@selector(onRowCheatPopup:)];
        btn.tag = row;
        btn.bordered = NO;
        btn.alignment = NSTextAlignmentLeft;
        btn.frame = NSMakeRect(8, textY, tableColumn.width - 14, textH);
        btn.font = [NSFont systemFontOfSize:12];
        btn.contentTintColor = HexColor(0xe6edf3);
        [cell addSubview:btn];
    } else if ([cid isEqualToString:@"ko"]) {
        NSButton* btn = [NSButton buttonWithTitle:[NSString stringWithUTF8String:item.game_ko.c_str()] target:self action:@selector(onRowCheatPopup:)];
        btn.tag = row;
        btn.bordered = NO;
        btn.alignment = NSTextAlignmentLeft;
        btn.frame = NSMakeRect(8, 8, tableColumn.width - 14, 52);
        btn.font = [NSFont systemFontOfSize:12];
        btn.contentTintColor = HexColor(0xe6edf3);
        [cell addSubview:btn];
    } else if ([cid isEqualToString:@"tid"] || [cid isEqualToString:@"ver"]) {
        const std::string& val = [cid isEqualToString:@"tid"] ? item.title_id : item.version;
        NSTextField* tf = [NSTextField labelWithString:[NSString stringWithUTF8String:val.c_str()]];
        tf.frame = NSMakeRect(4, 24, tableColumn.width - 8, 20);
        tf.alignment = NSTextAlignmentCenter;
        tf.font = [NSFont monospacedSystemFontOfSize:12 weight:NSFontWeightRegular];
        tf.textColor = HexColor(0xe6edf3);
        [cell addSubview:tf];
    } else if ([cid isEqualToString:@"cheats"]) {
        std::string ch = trim_copy(item.cheats);
        bool isNum = !ch.empty() && std::all_of(ch.begin(), ch.end(), [](unsigned char c) { return std::isdigit(c); });
        NSButton* btn = [NSButton buttonWithTitle:[NSString stringWithUTF8String:(isNum ? (ch + "개") : "보기").c_str()]
                                           target:self
                                           action:@selector(onRowCheatPopup:)];
        btn.tag = row;
        btn.frame = NSMakeRect(16, 19, tableColumn.width - 32, 30);
        [cell addSubview:btn];
    } else if ([cid isEqualToString:@"file"]) {
        NSMutableAttributedString* attr = [[NSMutableAttributedString alloc]
            initWithString:[NSString stringWithUTF8String:item.filename.c_str()]
                attributes:@{
                    NSForegroundColorAttributeName: HexColor(0x58a6ff),
                    NSUnderlineStyleAttributeName: @(NSUnderlineStyleSingle),
                    NSFontAttributeName: [NSFont monospacedSystemFontOfSize:12 weight:NSFontWeightRegular]
                }];
        NSButton* btn = [NSButton buttonWithTitle:@"" target:self action:@selector(onRowQuickDownload:)];
        btn.tag = row;
        btn.bordered = NO;
        btn.attributedTitle = attr;
        btn.frame = NSMakeRect(6, 20, tableColumn.width - 12, 28);
        [cell addSubview:btn];
    }

    return cell;
}

- (void)onRowCheckbox:(NSButton*)sender {
    NSInteger row = sender.tag;
    if (row < 0 || row >= static_cast<NSInteger>(_filtered.size())) return;
    const std::string& fn = _catalog[_filtered[row]].filename;
    if (sender.state == NSControlStateValueOn) _selectedFiles.insert(fn);
    else _selectedFiles.erase(fn);
    [self updateSelCount];
}

- (void)onRowCheatPopup:(NSButton*)sender {
    NSInteger row = sender.tag;
    if (row < 0 || row >= static_cast<NSInteger>(_filtered.size())) return;
    const auto& item = _catalog[_filtered[row]];
    const std::vector<std::string>* cachedPtr = _cheatCache.count(item.filename) ? &_cheatCache[item.filename] : nullptr;
    __weak AppDelegate* weakSelf = self;
    CheatPopupController* ctrl = [[CheatPopupController alloc] initWithItem:item cached:cachedPtr onDownload:^(std::string fn, std::string rp) {
        [weakSelf quickDownloadSingle:fn remotePath:rp];
    }];
    [_popups addObject:ctrl];
    [ctrl showWindow:nil];
}

- (void)onRowQuickDownload:(NSButton*)sender {
    NSInteger row = sender.tag;
    if (row < 0 || row >= static_cast<NSInteger>(_filtered.size())) return;
    const auto& item = _catalog[_filtered[row]];
    [self quickDownloadSingle:item.filename remotePath:item.remote_path];
}

@end

int main(int argc, const char* argv[]) {
    @autoreleasepool {
        NSApplication* app = [NSApplication sharedApplication];
        AppDelegate* del = [[AppDelegate alloc] init];
        app.delegate = del;
        [app run];
    }
    return 0;
}
