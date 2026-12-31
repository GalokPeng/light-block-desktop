// Optional repeatable performance probe. Uses the real window procedure and message
// queue with synthetic files. Hidden by default. Times application presents,
// not monitor scan-out. Run with LIGHTBLOCK_SHELF_BENCH=1 and --organizer-test.
// Use 2 for a short, click-through, non-activating on-screen check.
static bool measure_motion(HWND window) {
    wchar_t enabled[4]{};
    if(!GetEnvironmentVariableW(L"LIGHTBLOCK_SHELF_BENCH",enabled,4)|| (wcscmp(enabled,L"1")&&wcscmp(enabled,L"2")))return true;
    const bool visible=enabled[0]==L'2';
    auto& model=*shelf.model;
    for(int n=0;n<400;++n)
        model.entries.push_back({L"extra-"+std::to_wstring(n),L"Test "+std::to_wstring(n),model.groups[0].id,0,true});
    ++model.revision;
    bool was_fixture=shelf.fixture;
    shelf.fixture=true;
    shelf.reduced_motion=false;
    g_app.settings.organizer_alignment=2;
    g_app.settings.organizer_view=0;
    g_app.settings.organizer_custom_position=0;
    g_app.settings.organizer_screen=0;
    shelf.expanded=false;
    shelf.opacity_motion.reset(190);
    auto old_style=GetWindowLongPtrW(window,GWL_EXSTYLE);
    scope_exit done([&]{
        if(visible){
            ShowWindow(window,SW_HIDE);SetWindowLongPtrW(window,GWL_EXSTYLE,old_style);
        }
        shelf.fixture=was_fixture;shelf.probe=nullptr;
    });
    if(visible)SetWindowLongPtrW(window,GWL_EXSTYLE,old_style|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT);
    using Clock=std::chrono::steady_clock;
    auto pump=[&](int duration){
        auto until=Clock::now()+std::chrono::milliseconds(duration);
        while(Clock::now()<until){
            MSG msg;
            while(PeekMessageW(&msg,window,0,0,PM_REMOVE))DispatchMessageW(&msg);
            if(GetUpdateRect(window,nullptr,FALSE))paint(window);
            MsgWaitForMultipleObjects(0,nullptr,FALSE,6,QS_ALLINPUT);
        }
    };
    for(int height:{scaled(510),scaled(1320)}){
        RECT work{-30000,-30000,-26160,-27840};
        if(visible){
            if(height!=scaled(510))break;
            work=monitor_work(MonitorFromPoint({},MONITOR_DEFAULTTOPRIMARY));
            if(work.bottom-work.top<height+scaled(50))return false;
        }
        shelf.target=base_height();
        shelf.height_motion.reset(shelf.target);
        shelf.header_motion.reset(0);
        place(shelf.target,&work);
        if(visible)ShowWindow(window,SW_SHOWNOACTIVATE);
        pump(80);
        std::vector<double> gaps,cost,upload,paintCost;
        int transitions=0;shelf.reused_pixels=shelf.submitted_pixels=0;
        log_line(L"Organizer bench mode=%s dpi=%u width=%d",visible?L"visible":L"hidden",shelf.dpi,width(work));
        for(int i=0;i<8;++i){
            bool open=i%2==0;
            std::vector<FrameSample> frames;
            frames.reserve(128);
            shelf.probe=&frames;
            animate(open);
            shelf.target=open?height:base_height();
            shelf.height_motion.aim(shelf.target);
            shelf.layout_work=work;
            pump(550);
            shelf.probe=nullptr;
            if(shelf.height!=shelf.target||bool(IsWindowVisible(window))!=visible||IsWindowVisible(shelf.search))return false;
            double last=0;
            for(auto const& frame:frames){
                double portion=double(frame.height-base_height())/(height-base_height());
                if(portion<=0||portion>=.98)continue;
                if(last>0)gaps.push_back(frame.finish-last);
                cost.push_back(frame.cost);upload.push_back(frame.upload);paintCost.push_back(frame.cost-frame.upload);
                last=frame.finish;
            }
            transitions+=int(frames.size());
        }
        if(gaps.empty())return false;
        auto p95=[](auto& values){
            std::sort(values.begin(),values.end());
            return values[size_t(std::ceil(values.size()*.95))-1];
        };
        int late=int(std::count_if(gaps.begin(),gaps.end(),[](double g){return g>25;}));
        log_line(L"Organizer motion paint_p95=%.2f upload_p95=%.2f",p95(paintCost),p95(upload));
        log_line(L"Organizer motion reused=%llu painted=%llu",static_cast<unsigned long long>(shelf.reused_pixels),static_cast<unsigned long long>(shelf.submitted_pixels));
        log_line(L"Organizer motion 1000+ entries, 144 DPI, height=%d transitions=8 presents=%d active_gaps=%d p95_gap=%.2f ms p95_render=%.2f ms over25=%d",height,transitions,int(gaps.size()),p95(gaps),p95(cost),late);
    }
    return true;
}

// Pixel and input invariants. Run on the same hidden shelf as the opacity
// tests, without launching a shortcut or touching the user's Explorer session.
static bool motion_tests(HWND window){
    bool fixture=shelf.fixture;
    shelf.fixture=true;
    scope_exit reset([&]{shelf.fixture=fixture;shelf.expanded=false;shelf.reduced_motion=false;});
    g_app.settings.organizer_view=0;
    shelf.expanded=true;
    shelf.reduced_motion=false;
    shelf.hovered=-1;
    shelf.scroll=0;stop_scroll();
    auto m=metrics();
    int columns=5;
    RECT client{0,0,m.cell_width*columns+2*m.margin,scaled(510)};
    shelf.height=shelf.target=client.bottom;
    shelf.header_motion.reset(scaled(48));
    shelf.height_motion.reset(client.bottom);
    shelf.opacity_motion.reset(186);
    SetWindowPos(window,nullptr,-30000,-30000,client.right,client.bottom,SWP_NOACTIVATE|SWP_NOZORDER);
    auto render=[&]{return render_frame(window,client,client);};
    if(!render()||shelf.tiles.empty()){log_line(L"Shelf check %d failed",__LINE__);return false;}
    auto first=shelf.tiles.front().identity;
    auto point=POINT{m.margin+m.cell_width/2,shelf.viewport.top+1};
    auto header=point;header.y-=3;
    if(hit(point)!=0||hit(header)>=0){log_line(L"Shelf check %d failed",__LINE__);return false;}
    auto pixels=[&]{
        std::vector<uint32_t> result;
        for(int y=0;y<client.bottom;++y){
            auto row=shelf.surface.pixels()+size_t(y)*shelf.surface.stride();
            result.insert(result.end(),row,row+client.right);
        }
        return result;
    };
    auto resting=pixels();
    // Precision wheel input less than one notch, followed by a reversal.
    wheel(window,-WHEEL_DELTA/4);
    if(!shelf.scrolling||!shelf.clock.pending||shelf.scroll_motion.target!=m.row_height*.25){log_line(L"Shelf check %d failed",__LINE__);return false;}
    auto tick=[&](double seconds){shelf.clock.last=FrameClock::now()-seconds;advance_frame(window);};
    tick(.020);
    if(shelf.scroll<=0||shelf.scroll>=m.row_height/4||hit(header)>=0||hit(point)!=0){log_line(L"Shelf check %d failed",__LINE__);return false;}
    wheel(window,WHEEL_DELTA);tick(.3);
    if(!shelf.scroll_hint_until||pixels()==resting)return false;
    shelf.scroll_hint_until=FrameClock::now()-.01;shelf.clock.request(window);tick(.02);
    if(shelf.scroll_hint_until||!render())return false;
    if(shelf.scroll||shelf.scrolling||shelf.clock.pending||pixels()!=resting){log_line(L"Shelf check %d failed",__LINE__);return false;}
    // Partial rows must agree with hit-testing, including near the header,
    // where a visually clipped tile is no longer interactive.
    wheel(window,-WHEEL_DELTA);tick(.3);
    if(shelf.scroll!=m.row_height||hit(point)!=0||shelf.tiles.front().identity==first){log_line(L"Shelf check %d failed",__LINE__);return false;}
    auto anchor=shelf.tiles.front().identity;
    auto initialScroll=shelf.scroll;int cols=m.columns(client.right);
    auto& live=*shelf.model;
    auto savedSize=live.entries.size();
    for(int i=0;i<cols;++i){
        Entry extra{};extra.name=L"000New"+std::to_wstring(i);extra.path=extra.name;extra.pin=1;
        live.entries.push_back(extra);
    }
    ++live.revision;restore_anchor();stop_scroll();
    if(shelf.scroll!=initialScroll+m.row_height||!render()||shelf.tiles.front().identity!=anchor)return false;
    live.entries.resize(savedSize);++live.revision;restore_anchor();stop_scroll();
    if(shelf.scroll!=initialScroll||!render()||shelf.tiles.front().identity!=anchor)return false;
    wheel(window,-WHEEL_DELTA);tick(.015);
    int halfway=shelf.scroll;stop_scroll();tick(.3);
    if(halfway==m.row_height||shelf.scroll!=halfway||shelf.scrolling){log_line(L"Shelf check %d failed",__LINE__);return false;}
    auto shifted=pixels();
    shelf.cache.clear();
    if(!render()||pixels()!=shifted){log_line(L"Shelf check %d failed",__LINE__);return false;}
    shelf.reduced_motion=true;
    wheel(window,-30000);
    if(shelf.scroll!=scroll_limit(window)||shelf.scrolling||!render()){log_line(L"Shelf check %d failed",__LINE__);return false;}
    auto const& last=shelf.tiles.back();
    if(last.bounds.bottom>shelf.viewport.bottom||!last.current(*shelf.model)){log_line(L"Shelf check %d failed",__LINE__);return false;}
    wheel(window,30000);
    shelf.scroll_hint_until=0;
    if(shelf.scroll!=0||!render()||pixels()!=resting){log_line(L"Shelf check %d failed",__LINE__);return false;}
    hover_to(1);hover_to(2);hover_to(-1);
    if(!shelf.hovers.empty()||shelf.clock.pending){log_line(L"Shelf check %d failed",__LINE__);return false;}
    // Compare partial hover and idle recomposition. A changed entry keeps
    // its path, so a cache keyed only by index/path would display stale text.
    auto& entry=shelf.model->entries[shelf.tiles.front().index];
    entry.name=L"Changed";
    ++shelf.model->revision;
    if(!render()||pixels()==resting){log_line(L"Shelf check %d failed",__LINE__);return false;}
    auto revised=pixels();shelf.cache.clear();
    if(!render()||pixels()!=revised){log_line(L"Shelf check %d failed",__LINE__);return false;}
    if(shelf.cache.bytes>24*1024*1024||shelf.cache.cells.size()>240){log_line(L"Shelf check %d failed",__LINE__);return false;}
    shelf.cache.trim(0);
    if(shelf.cache.bytes||!shelf.cache.cells.empty()){log_line(L"Shelf check %d failed",__LINE__);return false;}
    // Sample a fixed trajectory with different refresh intervals. These are
    // synthetic time steps, not a claim about the physical display refresh.
    for(int hz:{60,120,144,165,240}){
        auto spring=shelf.scroll_motion;
        spring.reset(0);spring.aim(900);
        auto reference=spring;
        int steps=hz/5;
        for(int i=0;i<steps;++i)spring.step(1./hz);
        reference.step(double(steps)/hz);
        if(std::abs(spring.value-reference.value)>.001)return false;
        spring.aim(20);if(spring.step(30.)||spring.value!=20||spring.velocity!=0)return false;
    }
    log_line(L"Shelf anchor, fade, 60/120/144/165/240 Hz timing and resume checks passed");
    // SIMD and scalar tails must use exactly the same rounding.
    for(unsigned alpha=0;alpha<=255;++alpha){
        uint32_t bg=tint(RGB(213,33,86),255-alpha),fg=tint(RGB(24,230,128),alpha);
        uint32_t dst[7],src[7];
        std::fill_n(dst,7,bg);std::fill_n(src,7,fg);
        blend_span(dst,src,7);
        for(int i=0;i<6;++i)if(dst[i]!=dst[6]){log_line(L"Shelf check %d failed",__LINE__);return false;}
    }
    return !IsWindowVisible(window)&&!IsWindowVisible(shelf.search);
}
