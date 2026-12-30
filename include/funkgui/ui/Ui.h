#pragma once

// funkgui::ui (v0.29.0), the whole layer in one include: lengths and colours, Style and its setters, the flexbox
// LayoutTree, elements and their events, style sheets and tokens, the View that runs them as a funkgui::Panel, the
// ready-made components and overlays (Components.h), the two multi-line fields (TextArea.h for prose, CodeEditor.h for
// code), Markdown documents (Markdown.h) and transitions (Transition.h).
//
//   #include <funkgui/ui/Ui.h>
//   using namespace funkgui::ui;          // with `using namespace funkgui;` too, write ui::text() outside a View

#include <funkgui/ui/CodeEditor.h>
#include <funkgui/ui/Color.h>
#include <funkgui/ui/Components.h>
#include <funkgui/ui/Element.h>
#include <funkgui/ui/Events.h>
#include <funkgui/ui/Layout.h>
#include <funkgui/ui/Length.h>
#include <funkgui/ui/Markdown.h>
#include <funkgui/ui/Style.h>
#include <funkgui/ui/StyleSheet.h>
#include <funkgui/ui/TextArea.h>
#include <funkgui/ui/Transition.h>
#include <funkgui/ui/View.h>
