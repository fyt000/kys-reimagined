#include "IOSPlatform.h"
#include "GameUtil.h"

#import <UIKit/UIKit.h>

namespace KysIOS
{
bool initializePaths()
{
    const char* base = SDL_GetBasePath();
    if (!base) return false;
    GameUtil::PATH() = std::string(base) + "game/";
    char* preferences = SDL_GetPrefPath("KYS", "KYSChess");
    if (!preferences) return false;
    GameUtil::saveDirectoryOverride = preferences;
    SDL_free(preferences);
    return true;
}

void installBackButton(SDL_Window* window)
{
    UIWindow* native = (__bridge UIWindow*)SDL_GetPointerProperty(
        SDL_GetWindowProperties(window), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr);
    UIView* view = native.rootViewController.view ?: native;
    if (!view)
    {
        SDL_Log("Cannot attach the Back button: %s", SDL_GetError());
        return;
    }
    UIButton* button = [UIButton buttonWithType:UIButtonTypeSystem];
    button.translatesAutoresizingMaskIntoConstraints = NO;
    button.accessibilityLabel = @"返回或系統選單";
    button.tintColor = [UIColor colorWithRed:0.93 green:0.91 blue:0.84 alpha:1];
    button.backgroundColor = [UIColor colorWithWhite:0.10 alpha:0.72];
    button.layer.cornerRadius = BackButtonSize / 2;
    [button setImage:[UIImage systemImageNamed:@"xmark"] forState:UIControlStateNormal];
    [button addAction:[UIAction actionWithHandler:^(UIAction* action) {
        PointerInput::instance().enqueueApplicationContextMenuAction();
    }] forControlEvents:UIControlEventTouchUpInside];
    [view addSubview:button];
    [NSLayoutConstraint activateConstraints:@[
        [button.widthAnchor constraintEqualToConstant:BackButtonSize],
        [button.heightAnchor constraintEqualToConstant:BackButtonSize],
        [button.rightAnchor constraintEqualToAnchor:view.safeAreaLayoutGuide.rightAnchor],
        [button.bottomAnchor constraintEqualToAnchor:view.safeAreaLayoutGuide.bottomAnchor],
    ]];
}
}
