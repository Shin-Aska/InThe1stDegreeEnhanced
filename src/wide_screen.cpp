// SPDX-License-Identifier: GPL-3.0-only
#include "story_screen.hpp"
#include "menu_theme.hpp"

#include <algorithm>
#include <stdexcept>

namespace story {
namespace {
using namespace cue::menu;
using Shelf = checkpoint::OfficeShelf;
constexpr SDL_Color line{166,112,47,255}, muted{170,156,132,255};

SDL_FRect inset(SDL_FRect area, float x, float y = 0)
{
    return {area.x+x, area.y+y, area.w-2*x, area.h-2*y};
}

SDL_FRect cell(SDL_FRect area, int index, int columns, int rows)
{
    const float w = area.w/columns, h = area.h/rows;
    return {area.x + index%columns*w, area.y + index/columns*h, w, h};
}

Texture ui_texture(SDL_Renderer* renderer, int w, int h, SDL_PixelFormat format, const Uint8* pixels)
{
    Texture result(SDL_CreateTexture(renderer,format,SDL_TEXTUREACCESS_STATIC,w,h),SDL_DestroyTexture);
    if (!result || !SDL_UpdateTexture(result.get(),nullptr,pixels,w*SDL_BYTESPERPIXEL(format)) ||
        !SDL_SetTextureScaleMode(result.get(),SDL_SCALEMODE_LINEAR) ||
        !SDL_SetTextureBlendMode(result.get(),SDL_BLENDMODE_BLEND)) throw std::runtime_error(SDL_GetError());
    return result;
}
} // namespace

void Screen::symbol(Symbol icon, SDL_FRect destination)
{
    if (!symbols) {
        static constexpr Uint8 pixels[]{
#include "case_tools.inc"
        };
        symbols = ui_texture(renderer,576,72,SDL_PIXELFORMAT_RGBA32,pixels);
    }
    const SDL_FRect source{72.f*int(icon),0,72,72};
    if (!SDL_RenderTexture(renderer,symbols.get(),&source,&destination)) throw std::runtime_error(SDL_GetError());
}

// Both rendering paths register the same story commands with Screen. The game,
// saved actions, audio previews and keyboard navigation use that one button list.
class WideScreen {
    Screen& s;
    const Display& view;
    const WideLayout& layout;
    const Game& game;
    const Profile& profile;
    SDL_FRect file, deck;
    bool column;

    void rule(SDL_FRect area) { s.rect({area.x,area.y,area.w,1},line); }

    void heading(SDL_FRect area, std::string_view text)
    {
        const float y = area.y + (area.h-40)/2;
        s.rect({area.x+7,y+7,14,26},bar_blue);
        s.menu_heading(area.x+2,text,bar_amber,y);
        rule({area.x, area.y+area.h-1, area.w, 1});
    }

    void text(SDL_FRect area, std::string_view value, SDL_Color ink, bool center = false)
    {
        const auto width = s.text_width(value);
        if (width <= area.w) {
            s.print(area.x+(center ? (area.w-width)/2 : 0),area.y+(area.h-15)/2,value,ink);
            return;
        }
        // A three-question set has room for three lines per question on
        // the narrowest ultrawide panel. Break at spaces, including at 21:9.
        std::array<std::string_view,3> lines{};
        int count = 0;
        while (count+1<int(lines.size()) && (count+2)*15<=area.h && s.text_width(value)>area.w) {
            auto split = value.rfind(' ');
            while (split!=value.npos && s.text_width(value.substr(0,split))>area.w)
                split = split ? value.rfind(' ',split-1) : value.npos;
            if (split==value.npos) break;
            lines[count++] = value.substr(0,split);
            value.remove_prefix(split+1);
        }
        float y = area.y+(area.h-15*(count+1))/2;
        for (int i=0; i<count; ++i, y+=15) s.print(area.x,y,lines[i],ink);
        if (s.text_width(value)<=area.w) s.print(area.x,y,value,ink);
        else {
            while (!value.empty() && s.text_width(value)+s.text_width("...")>area.w) value.remove_suffix(1);
            s.print(area.x,y,std::string(value)+"...",ink);
        }
    }

    void marker(SDL_FRect r)
    {
        for (int i=0; i<8; ++i) s.rect({r.x+6+i,r.y+r.h/2-8+i,1,16.f-2*i},bar_red);
    }

    SDL_Color row_background(SDL_FRect area, Action action, Id value, bool active, bool enabled, bool framed)
    {
        const bool hot = enabled && s.add(area,action,value);
        if (hot || active) s.rect(area,bar_hover);
        if (framed) {
            SDL_SetRenderDrawColor(s.renderer,255,190,85,255);
            SDL_RenderRect(s.renderer,&area);
        }
        if (active || hot) marker(area);
        return hot || active ? bar_white : !enabled ? muted : framed ? bar_amber : bar_gold;
    }

    void row(SDL_FRect area, std::string_view name, Action action, Id value = 0,
             bool active = false, bool enabled = true, bool framed = false)
    {
        const auto ink = row_background(area,action,value,active,enabled,framed);
        if (action==Action::trial) {
            const float x = area.x+(area.w-s.text_width(name)-28)/2;
            s.symbol(Symbol::court,{x,area.y+area.h/2-11,22,22});
            s.print(x+28,area.y+area.h/2-7,name,ink);
        } else if (framed) {
            const float width = s.text_width(name);
            const float size = width>area.w-32 ? (area.w-32)/width : 1.f;
            s.print(area.x+(area.w-width*size)/2,area.y+(area.h-15*size)/2,name,ink,false,size);
        } else text({area.x+19,area.y,area.w-23,area.h},name,ink);
    }

    void mast(std::string_view title)
    {
        heading({file.x+10,file.y+2,file.w-20,38},title);
        const float w = std::min(file.w,200.f);
        const SDL_FRect art{file.x+(file.w-w)/2,file.y+40,w,w/2};
        SDL_RenderTexture(s.renderer,s.bridge.get(),nullptr,&art);
    }

    SDL_FRect footer() const { return {file.x+11, file.y+file.h-55, file.w-22, 42}; }

    void spoken(SDL_FRect area, std::string_view label, Id command)
    {
        const SDL_FRect voice{area.x,area.y,36,area.h};
        const SDL_FRect question{area.x+36,area.y,area.w-36,area.h};
        const bool preview = s.add(voice,Action::preview,command);
        const bool hot = s.add(question,Action::choose,command);
        if (preview || hot) s.rect(area,bar_hover);
        s.symbol(preview || s.previewing==command ? Symbol::listening : Symbol::speaker,
                 {voice.x+7,voice.y+voice.h/2-10,20,20});
        text(inset(question,3),label,hot || preview ? bar_white : bar_gold);
    }

    void topics()
    {
        if (game.active < 0) return;
        const auto& witness = game.data->witnesses.at(game.active);
        SDL_FRect topics = column ? SDL_FRect{deck.x,deck.y,deck.w,110} :
                                    SDL_FRect{deck.x,deck.y,deck.w*.235f,deck.h};
        SDL_FRect questions = column ? SDL_FRect{deck.x,deck.y+114,deck.w,deck.h-114} :
            SDL_FRect{deck.x+topics.w+28,deck.y,deck.w-topics.w-28,deck.h};
        if (!column) s.rect({topics.x+topics.w+14,deck.y+3,1,deck.h-6},line);
        for (auto* box : {&topics,&questions}) {
            heading({box->x,box->y,box->w,32},box==&topics ? "Topics" : "Questions");
            box->y += 34;
            box->h -= 34;
        }
        int next = 0;
        for (auto t : witness.topics) {
            const auto choices = game.choices(t);
            if (choices.empty() && game.phase == Phase::defense && !game.current.contains(t)) continue;
            const int index = witness.side == 1 ? game.data->topic_rows.at(t)[game.in_court() ? 1 : 0] : next++;
            row(cell(topics,index,1,3),game.data->topics.at(t),Action::topic,t,s.topic==t,!choices.empty());
            if (s.topic != t) continue;
            int i = 0;
            for (auto q : choices)
                spoken(cell(questions,i++,1,std::max(2,int(choices.size()))),game.data->questions.at(q).label,q);
        }
        if (!s.topic) text(questions,"Select a topic",muted);
    }

    void navigation(bool interview)
    {
        const bool horizontal = layout.horizontal || column;
        if (!horizontal) mast("Case file");
        const auto shelf = view.shelf;
        const bool recordings = shelf==Shelf::tapes && view.collection>=0;
        const SDL_FRect bar = column ? SDL_FRect{400,0,465,39} : file;
        float y = file.y+144;
        const auto section = [&](int index, std::string_view label, Action action, bool active) {
            auto r = horizontal ? cell(bar,index,column ? 3 : 4,1) : SDL_FRect{file.x+10,y,file.w-20,48};
            if (!horizontal) { rule(r); y += r.h; }
            r = inset(r,1,2);
            const bool hot = s.add(r,action);
            if (active || hot) s.rect(r,bar_hover);
            constexpr Symbol icons[]{Symbol::people,Symbol::tape,Symbol::document};
            s.symbol(icons[index],{r.x+6,r.y+r.h/2-11,22,22});
            s.print(r.x+36,r.y+r.h/2-7,label,active || hot ? bar_white : bar_amber);
            if (!horizontal) {
                const bool open = (index==0 && interview) || (index==1 && recordings);
                const float right = r.x+r.w-6, cy = r.y+r.h/2;
                for (int i=0; i<5; ++i)
                    s.rect(open ? SDL_FRect{right-9+i,cy-2+i,9.f-2*i,1} :
                                  SDL_FRect{right-5+i,cy-4+i,1,9.f-2*i},bar_amber);
            }
        };
        section(0,"WITNESSES",Action::witnesses,shelf==Shelf::witnesses && !interview);
        if (interview && !horizontal) {
            for (const auto& w : view.office.witnesses) {
                const Id who = w.id-601;
                row({file.x+13,y,file.w-26,30},w.title,Action::choose,visit+who,who==game.active,
                    who!=game.active && game.has_questions(who));
                y += 30;
            }
        }
        section(1,"TAPES",Action::tapes,shelf==Shelf::tapes && !recordings);
        if (recordings && !horizontal) {
            int i = 0;
            for (const auto& tape : view.office.tapes) {
                row({file.x+13,y,file.w-26,28},tape.title,Action::collection,Id(i),i==view.collection);
                ++i;
                y += 28;
            }
        }
        section(2,"DOCUMENTS",Action::documents,shelf==Shelf::documents);
        if (!horizontal) rule({file.x+10,y,file.w-20,1});
        row(layout.horizontal ? inset(cell(file,3,4,1),6,1) : footer(),"Go to trial",Action::trial,0,false,true,true);
    }

    void document_list(SDL_FRect area, bool single_column)
    {
        const auto& docs = view.office.documents;
        const int columns = single_column ? 1 : 3;
        const int rows = (int(docs.size())+columns-1)/columns;
        // Use one size for the whole list so names and photo numbers stay together.
        int longest = 1;
        for (const auto& doc : docs) longest = std::max(longest,s.text_width(doc.title));
        const float size = std::min(1.f,(area.w/columns-20)/longest);
        for (Id i=0; i<docs.size(); ++i) {
            const auto entry = cell(area,i,columns,rows);
            const bool active = view.document && view.document_id==docs[i].artwork.bitmap;
            const auto ink = row_background(entry,Action::document,i,active,true,false);
            s.print(entry.x+17,entry.y+(entry.h-15*size)/2,docs[i].title,ink,false,size);
        }
    }

    void documents()
    {
        // Keep Exit first for the existing Enter shortcut.
        const auto back = layout.horizontal ? inset(file,10,1) : footer();
        row(back,"Back to documents",Action::documents,0,false,true,true);
        if (layout.horizontal) {
            document_list(deck,false);
        } else {
            mast("Documents");
            document_list({file.x+6,file.y+144,file.w-12,file.h-206},true);
        }
    }

    void witnesses(disc::Image& first)
    {
        s.load_portraits(first);
        const auto& list = view.office.witnesses;
        const float after = column ? 32 : 0;
        SDL_FRect cards{deck.x,deck.y,deck.w,deck.h-after};
        for (int i=0; i<int(list.size()); ++i) {
            const auto box = inset(cell(cards,i,column ? 1 : 3,column ? 3 : 1),3,3);
            const Id who = list[i].id-601;
            const bool enabled = game.has_questions(who);
            const bool hot = enabled && s.add(box,Action::choose,visit+who);
            if (hot) s.rect(box,bar_hover);
            const float size = std::min(67.f, box.h-4);
            if (s.images.contains(s.portraits.at(who)))
                s.draw(s.portraits.at(who),{box.x+2,box.y+(box.h-size)/2,size,size});
            const float x = box.x+size+14;
            s.print(x,box.y+box.h/2-18,list[i].title,hot ? bar_white : enabled ? bar_gold : muted);
            s.print(x,box.y+box.h/2+3,enabled ? "Interview" : "Complete",enabled ? bar_amber : muted);
        }
        row(column ? SDL_FRect{deck.x,deck.y+deck.h-32,deck.w,32} :
                     SDL_FRect{deck.x+deck.w-182,deck.y-32,182,30},
            "Play introduction",Action::intro);
    }

    void recordings()
    {
        const auto& clips = view.office.tapes.at(view.collection).clips;
        int n = 0;
        auto area = deck;
        if (column) area.h -= 30;
        for (Id i=0; i<clips.size();) {
            const Id first = i;
            bool playing = false;
            do {
                playing |= clips[i].path == view.current_movie;
                ++i;
            } while (i<clips.size() && clips[i].tape_asset == clips[first].tape_asset);
            row(cell(area,n++,column ? 1 : 3,column ? 9 : 3),clips[first].title,Action::tape,first,playing);
        }
        row(column ? SDL_FRect{area.x,area.y+area.h,area.w,30} :
                     SDL_FRect{deck.x+deck.w-110,deck.y-32,110,30},"Play all",Action::play_all);
    }

    void office(disc::Image& first)
    {
        if (view.document) { documents(); return; }
        const bool interview = view.shelf==Shelf::witnesses && !s.list && game.active>=0;
        if (column) mast("Case file");
        navigation(interview);
        if (interview) {
            topics();
            if (!game.has_questions(game.active))
                row(cell(deck,1,2,1),"Return to witnesses",Action::witnesses);
            return;
        }
        const bool tapes = view.shelf==Shelf::tapes, docs = view.shelf==Shelf::documents;
        const bool collection = tapes && view.collection>=0;
        heading({deck.x,deck.y,deck.w,32},docs ? "Documents" : collection ? "Recordings" : tapes ? "Tapes" : "Witnesses");
        deck.y += 32;
        deck.h -= 32;
        if (docs) document_list(deck,column);
        else if (collection) recordings();
        else if (tapes) {
            for (Id i=0; i<view.office.tapes.size(); ++i)
                row(cell(deck,i,column ? 1 : 2,column ? 4 : 2),view.office.tapes[i].title,Action::collection,i);
        } else witnesses(first);
    }

    void court()
    {
        if (!layout.horizontal) mast("Courtroom");
        const auto action = layout.horizontal ? inset(file,10,1) : footer();
        switch (game.phase) {
        case Phase::prediction:
            heading({deck.x,deck.y,deck.w,32},"Prediction");
            deck.y += 34;
            deck.h -= 34;
            for (Id i=0; i<4; ++i)
                spoken(cell(deck,i,column ? 1 : 2,column ? 4 : 2),profile.predictions[i],predict+i);
            break;
        case Phase::opening:
            for (int i=0; i<2; ++i) {
                auto group = cell(deck,i,1,2);
                const auto motive = i ? "Jealousy" : "Art theft";
                if (column) {
                    text({group.x+8,group.y,group.w-8,28},motive,bar_amber);
                    group.y += 28;
                    group.h -= 28;
                } else {
                    text({group.x+8,group.y,132,group.h},motive,bar_amber);
                    group.x += 140;
                    group.w -= 140;
                }
                for (Id j=0; j<3; ++j)
                    row(cell(group,j,column ? 1 : 3,column ? 3 : 1),profile.opening[j],Action::choose,
                        (i ? opening_jealousy : opening_theft)+j,game.promises[i]==j);
            }
            row(action,"Done",Action::choose,submit_opening,false,game.opening_ready(),true);
            break;
        case Phase::call: {
            heading({deck.x,deck.y,deck.w,32},"Call a witness");
            deck.y += 34;
            deck.h -= 34;
            int i = 0;
            for (const auto& [id,name] : game.data->call_list) {
                if (id==3 && !game.looper_unlocked()) continue;
                row(cell(deck,i++,column ? 1 : 2,column ? 4 : 2),name,Action::choose,call+id,false,game.available.contains(id));
            }
            if (game.regular_called()) row(action,"Rest case",Action::rest,0,false,true,true);
            break;
        }
        case Phase::result: {
            constexpr std::string_view grades[]{"Not guilty","Manslaughter","Second degree","First degree"};
            const auto upper = cell(deck,0,1,2);
            if (game.directed_acquittal) text(upper,"Directed acquittal",bar_gold,true);
            else {
                text(cell(upper,0,1,2),game.theft_verdict==5401 ? "Grand theft  /  Guilty" : "Grand theft  /  Not guilty",bar_gold,true);
                text(cell(upper,1,1,2),"Murder  /  "+std::string(grades[game.murder_verdict-5425]),bar_gold,true);
            }
            const auto lower = cell(deck,1,1,2);
            row(cell(lower,0,column ? 1 : 3,column ? 3 : 1),game.directed_acquittal ? "Replay ruling" : "Replay verdict",Action::replay);
            row(cell(lower,1,column ? 1 : 3,column ? 3 : 1),"Credits",Action::credits);
            row(cell(lower,2,column ? 1 : 3,column ? 3 : 1),"New case",Action::new_case);
            text(action,"Score  /  "+std::to_string(game.score)+" of 100",bar_amber,true);
            break;
        }
        default:
            if (!column && !layout.horizontal) {
                heading({file.x+12,file.y+165,file.w-24,38},"Witness");
                text({file.x+15,file.y+212,file.w-30,32},game.data->witnesses.at(game.active).name,bar_gold);
                text({file.x+15,file.y+244,file.w-30,32},game.phase==Phase::defense ? "Defense" : "Prosecution",bar_amber);
            }
            row(action,game.no_questions() ? "No questions" : "Done with witness",Action::dismiss,0,false,true,true);
            topics();
        }
    }

    void confirm()
    {
        const auto a = *s.confirm;
        const auto question = a==Action::new_case ? "Leave this case and start over?" :
            profile.confirmations[a==Action::trial ? 0 : a==Action::rest ? 1 : 2].question;
        const SDL_FRect dialog{(layout.width-492)/2,220,492,128};
        s.rect(dialog,bar_black);
        rule(dialog);
        rule({dialog.x,dialog.y+dialog.h,dialog.w,1});
        text({dialog.x+12,dialog.y+5,dialog.w-24,56},question,bar_gold,true);
        row({dialog.x+18,dialog.y+68,216,40},a==Action::new_case ? "New case" : profile.yes,Action::confirm,0,false,true,true);
        row({dialog.x+258,dialog.y+68,216,40},a==Action::new_case ? "Go back" : profile.no,Action::cancel,0,false,true,true);
    }

    void title()
    {
        if (!layout.horizontal) mast("Main menu");
        const auto choice = [&](int i) {
            if (layout.horizontal) return inset(cell(file,i,4,1),2,1);
            if (i==3) return footer();
            return cell({file.x+12,file.y+161,file.w-24,162},i,1,3);
        };
        row(choice(0),"Play introduction",Action::intro);
        row(choice(1),"Resume case",Action::resume);
        row(choice(2),"Quit",Action::quit);
        if (game.phase==Phase::result) row(choice(3),"Case results",Action::results,0,false,true,true);
        else row(choice(3),"Skip to office",Action::office,0,false,true,true);
    }

    void playback_button(SDL_FRect area, std::string_view name, Action action, std::string_view key)
    {
        const auto ink = row_background(area,action,0,false,true,action==Action::skip);
        const float y = area.y+area.h/2;
        s.print(area.x+19,y-7,name,ink);
        const float width = std::max(28,s.text_width(key)+14);
        const SDL_FRect cap{area.x+area.w-width-10,y-11,width,22};
        s.rect(cap,bar_hover);
        s.rect({cap.x,cap.y+cap.h-1,cap.w,1},bar_blue);
        text(cap,key,bar_gold,true);
    }

    void playback()
    {
        if (!layout.horizontal) mast("Playback");
        const auto button = [&](int i) {
            if (layout.horizontal) return inset(cell(file,i,3,1),6,1);
            if (i==2) return footer();
            const auto area = cell({file.x+11,file.y+144,file.w-22,96},i,1,2);
            rule(area);
            return inset(area,0,2);
        };
        playback_button(button(0),view.paused ? "Resume" : "Pause",Action::play_pause,"Space");
        playback_button(button(1),"Restart",Action::restart,"R");
        playback_button(button(2),"Skip scene",Action::skip,"Esc");
        if (!layout.horizontal) rule({file.x+11,file.y+240,file.w-22,1});

        if (!view.question || deck.h<=0) return;
        const auto& question = game.data->questions.at(view.question);
        const auto& witness = game.data->witnesses.at(game.active);
        // A follow-up can be asked under a different topic from its original one.
        const auto& topic = game.data->topics.at(s.topic);
        if (column) {
            const auto y = file.y+260;
            heading({deck.x,y,deck.w,36},"Question");
            text({deck.x,y+42,deck.w,26},witness.name+" / "+topic,bar_amber);
            text({deck.x,y+74,deck.w,60},question.label,bar_gold);
        } else {
            const auto w = deck.w*.235f;
            const auto y = deck.y+(deck.h-74)/2;
            heading({deck.x,y,w,34},witness.name);
            heading({deck.x+w+28,y,deck.w-w-28,34},"Question");
            text({deck.x+4,y+36,w-4,38},topic,bar_amber);
            text({deck.x+w+32,y+36,deck.w-w-32,38},question.label,bar_gold);
        }
    }

public:
    WideScreen(Screen& screen, const Display& display, const WideLayout& space)
        : s(screen), view(display), layout(space), game(screen.game), profile(game.data->profile),
          file(space.file), deck(inset(space.controls,12,4)), column(space.side) {}

    void draw(disc::Image& first)
    {
        if (!column && deck.h > 0) rule(layout.controls);
        if (view.title) title();
        else if (view.playing && !s.previewing) playback();
        else {
            if (view.playing) {
                const float left = std::max(392.f,layout.width-306);
                row({left,2,layout.width-220-left,36},"Skip",Action::skip);
            }
            if (game.phase == Phase::office) office(first);
            else court();
        }
        // The bridge artwork can span the whole sidebar on a 16:9 canvas.
        if (layout.horizontal) rule(file);
        else s.rect({file.x,file.y,1,file.h},bar_rule);
        if (s.confirm) {
            // Keep the underlying scene visible but restrict input to the prompt.
            s.buttons.clear();
            SDL_BlendMode blend;
            SDL_GetRenderDrawBlendMode(s.renderer,&blend);
            SDL_SetRenderDrawBlendMode(s.renderer,SDL_BLENDMODE_BLEND);
            s.rect({0,WideLayout::top,layout.width,WideLayout::height},{0,0,0,156});
            SDL_SetRenderDrawBlendMode(s.renderer,blend);
            confirm();
        }
    }
};

void Screen::render_wide(const Display& view, const WideLayout& layout, disc::Image& first)
{
    buttons.clear();
    if (!bridge) {
        static constexpr Uint8 pixels[]{
#include "case_bridge.inc"
        };
        bridge = ui_texture(renderer,640,320,SDL_PIXELFORMAT_RGB24,pixels);
    }
    WideScreen(*this,view,layout).draw(first);
    if (focus>=int(buttons.size())) focus=-1;
}
} // namespace story
