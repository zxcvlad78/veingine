#pragma once
#include "veingine/ui/context.hpp"
#include <string.h>

namespace word_edit_fixture {
// Both public widget paths run this same exact UTF-8 behavioral contract.
template<typename Run,typename Check>
void exercise(char *text,Run run,Check check) {
    using namespace veingine::ui;
    const char initial[]="alpha/beta\xc2\xa0\xd0\x96\xd1\x83\xd0\xba  tail";
    strcpy(text,initial);
    check(run(UI_HOME),"word fixture home");
    check(run(UI_WORD|UI_RIGHT)&&run(UI_WORD|UI_RIGHT),"word forward stops at punctuation and next identifier");
    check(run(UI_WORD|UI_SHIFT|UI_RIGHT)&&run(UI_DELETE)&&
          !strcmp(text,"alpha/\xd0\x96\xd1\x83\xd0\xba  tail"),"word selection spans Unicode whitespace");
    check(run(UI_WORD|UI_DELETE)&&!strcmp(text,"alpha/tail"),"forward word erase Cyrillic and spaces");
    check(run(UI_WORD|UI_BACKSPACE)&&!strcmp(text,"alphatail"),"backward punctuation erase");
    check(run(UI_WORD|UI_BACKSPACE)&&!strcmp(text,"tail"),"backward word erase from middle");
    check(run(UI_END)&&run(UI_WORD|UI_BACKSPACE)&&!text[0],"last word erase");
    strcpy(text,"\xd0\x90\xe3\x80\x80\xf0\x9f\x98\x80");
    check(run(UI_END)&&run(UI_WORD|UI_LEFT)&&run(UI_WORD|UI_SHIFT|UI_LEFT)&&run(UI_DELETE)&&
          !strcmp(text,"\xf0\x9f\x98\x80"),"backward selection full scalars and ideographic space");
    check(run(UI_WORD|UI_BACKSPACE)&&!strcmp(text,"\xf0\x9f\x98\x80"),"backward boundary is no-op");
    check(run(UI_WORD|UI_DELETE)&&!text[0]&&run(UI_WORD|UI_DELETE),"forward boundary is no-op");
    strcpy(text,"one two");
    check(run(UI_HOME)&&run(UI_WORD|UI_SHIFT|UI_RIGHT)&&run(UI_WORD|UI_LEFT)&&
          run(UI_DELETE)&&!strcmp(text,"ne two"),"unshifted movement collapses existing selection");
}
}
