/* SPDX-License-Identifier: GPL-3.0-or-later
 * Windows display host: one finished PFD/ND picture per simulator frame.
 * The capture follows the monitor's 60 Hz, not the simulator. Some simulator frames got two pictures (one was lost) and
 * others none, so a moving map stood still and jumped. The plugin publishes a state at the start of each simulator frame
 * and fetches the pictures about 10 ms later; the host hands exactly one waiting picture over in between.
 * No Windows calls here: test_xpkit_pace.cpp runs anywhere. */
#pragma once
#include <climits>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

class XpkitPace {
public:
    using Picture=std::unique_ptr<unsigned char[]>;
    static constexpr size_t MaxWaiting=3;
    static constexpr int Watched=40;
    static constexpr double Late=.1;   /* no simulator frame for this long (loading, a stall): do not wait for one */
    struct Ready {Picture pixels;double began=0;};

    explicit XpkitPace(size_t bytes):size(bytes){}
    /* A buffer to draw the next picture into. */
    Picture buffer() {
        std::lock_guard<std::mutex> lock(mutex);
        if(spare.empty())return Picture(new unsigned char[size]);
        Picture p=std::move(spare.back());spare.pop_back();return p;
    }
    /* A fixed number of pictures, all given back once at the start: a free one, else the oldest that waits, else none. */
    Picture reuse() {
        std::lock_guard<std::mutex> lock(mutex);
        if(spare.empty()&&!waiting.empty())drop();
        Picture p;if(!spare.empty()){p=std::move(spare.front());spare.erase(spare.begin());}   /* the one that is free longest: the others may still be on the screen */
        return p;
    }
    /* Free the memory of the buffers that are not in use. */
    void trim(){std::lock_guard<std::mutex> lock(mutex);spare.clear();spare.shrink_to_fit();}
    void give_back(Picture p){std::lock_guard<std::mutex> lock(mutex);spare.push_back(std::move(p));}
    void add(Picture p,double began) {
        std::lock_guard<std::mutex> lock(mutex);
        while(waiting.size()>=MaxWaiting)drop();
        waiting.push_back({std::move(p),began});
    }
    /* A new state number is a new simulator frame. True: take() now. */
    bool due(unsigned state,double now) {
        frame=!(state&1u)&&state!=seen;
        if(frame){seen=state;tick=now;return true;}
        return now-tick>Late;
    }
    /* The picture to hand over after due(), or none. */
    Ready take() {
        std::lock_guard<std::mutex> lock(mutex);
        Ready next;
        if(waiting.empty()){if(frame){++empty;least=0;}}
        else {
            if(!frame)while(waiting.size()>1)drop();
            next=std::move(waiting.front());waiting.pop_front();
            if((int)waiting.size()<least)least=(int)waiting.size();
            /* one that was waiting at every one of the last frames is only delay */
            if(frames>=Watched&&least>0){spare.push_back(std::move(next.pixels));next=std::move(waiting.front());waiting.pop_front();++skipped;}
        }
        if(++frames>Watched){frames=0;least=INT_MAX;}
        return next;
    }
    /* The newest waiting picture at once, without waiting for a simulator frame; the older ones are dropped. */
    Ready newest() {
        std::lock_guard<std::mutex> lock(mutex);
        while(waiting.size()>1)drop();
        Ready next;if(!waiting.empty()){next=std::move(waiting.front());waiting.pop_front();}
        return next;
    }
    /* Nothing that waits may be shown any more. */
    void clear(){std::lock_guard<std::mutex> lock(mutex);while(!waiting.empty())drop();}
    int skipped=0,empty=0;
private:
    void drop(){spare.push_back(std::move(waiting.front().pixels));waiting.pop_front();++skipped;}
    const size_t size;std::mutex mutex;std::deque<Ready> waiting;std::vector<Picture> spare;
    unsigned seen=0;double tick=0;bool frame=false;int least=INT_MAX,frames=0;
};
