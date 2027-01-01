/* The Windows display host's picture pacing (a380x_xpkit_pace.hpp): pictures from a 60 Hz capture, one per simulator frame. */
#undef NDEBUG
#include "a380x_xpkit_pace.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

static void put(XpkitPace &q,int number){auto p=q.buffer();memcpy(p.get(),&number,sizeof(number));q.add(std::move(p),number);}
static int get(XpkitPace &q){auto r=q.take();if(!r.pixels)return -1;int n;memcpy(&n,r.pixels.get(),sizeof(n));assert(r.began==n);q.give_back(std::move(r.pixels));return n;}

/* fps simulator frames a second; the page needs draw seconds, the capture shows it at the next 1/60 s, the plugin fetches
 * 10 ms into the frame. Returns the share of frames in which the fetched picture is exactly one newer. */
static double run(double fps,double draw,bool paced,int *longest) {
    XpkitPace q(sizeof(int));const double step=.001;const int frames=int(fps*20);
    int produced=0,shown=-1,newest=-1,steady=0,still=0;*longest=0;
    int fetched=-1;double now=0;unsigned state=2;int counted=0;
    for(int f=0;f<frames;++f) {
        double start=f/fps+.0015*std::sin(f*1.7),end=(f+1)/fps+.0015*std::sin((f+1)*1.7);bool taken=false;
        if(q.due(state+=2,start)&&paced){int n=get(q);if(n>=0)shown=n;}
        for(now=start;now<end;now+=step) {
            /* picture k was started at frame k and is captured at the first 60 Hz tick after it is drawn */
            while(produced<=f) {
                double drawn=produced/fps+.0015*std::sin(produced*1.7)+draw+.002*std::sin(produced*2.3);
                if(now<std::ceil(drawn*60)/60)break;
                newest=produced;if(paced)put(q,produced);++produced;
            }
            if(!taken&&now-start>=.010) {
                taken=true;int n=paced?shown:newest;
                if(f>fps*3){++counted;if(n==fetched+1){++steady;still=0;}else if(n==fetched&&++still>*longest)*longest=still;}
                assert(n>=fetched);fetched=n;
            }
        }
    }
    return double(steady)/counted;
}
int main() {
    {   /* order, reuse, the limit */
        XpkitPace q(sizeof(int));assert(q.due(2,1)&&get(q)==-1&&q.empty==1);
        for(int i=0;i<5;++i)put(q,i);
        assert(q.skipped==2&&!q.due(2,1.01)&&!q.due(3,1.02));
        assert(q.due(4,1.03)&&get(q)==2);assert(q.due(6,1.05)&&get(q)==3);
        /* simulator frames stop: the newest picture without waiting */
        put(q,5);put(q,6);assert(!q.due(6,1.10)&&q.due(6,1.20)&&get(q)==6);
        assert(q.due(6,1.21)&&get(q)==-1&&q.empty==1);
    }
    {   /* a picture that always waits is only delay: it goes within two watch periods */
        XpkitPace q(sizeof(int));int n=0,got=-1;put(q,n++);put(q,n++);
        for(int f=0;f<2*XpkitPace::Watched+4;++f){assert(q.due(2+2*f,f*.03));got=get(q);put(q,n++);}
        assert(q.skipped==1);(void)got;
    }
    {   /* before a comparison the newest one goes at once and nothing is left; what must not be shown is thrown away */
        XpkitPace q(sizeof(int));put(q,1);put(q,2);put(q,3);
        auto r=q.newest();int n=0;assert(r.pixels);memcpy(&n,r.pixels.get(),sizeof(n));assert(n==3&&q.skipped==2);q.give_back(std::move(r.pixels));
        assert(!q.newest().pixels&&q.due(2,1)&&get(q)==-1);
        put(q,4);put(q,5);q.clear();assert(q.due(4,1.02)&&get(q)==-1);put(q,6);assert(q.due(6,1.04)&&get(q)==6);
    }
    {   /* a fixed number of pictures (shared textures): a free one, else the oldest that waits, never one more */
        XpkitPace q(sizeof(int));assert(!q.reuse());
        for(int i=0;i<4;++i){XpkitPace::Picture p(new unsigned char[sizeof(int)]);memcpy(p.get(),&i,sizeof(i));q.give_back(std::move(p));}
        auto number=[](const XpkitPace::Picture &p){int n;memcpy(&n,p.get(),sizeof(n));return n;};
        XpkitPace::Picture shown=q.reuse();bool seen[4]{};seen[number(shown)]=true;
        for(int i=0;i<3;++i){auto p=q.reuse();assert(p&&!seen[number(p)]);seen[number(p)]=true;q.add(std::move(p),i);}
        auto oldest=q.reuse();assert(oldest&&number(oldest)!=number(shown)&&q.skipped==1);
        q.add(std::move(oldest),3);assert(q.due(2,1));auto r=q.take();assert(r.pixels&&r.began==1);   /* 0 was dropped, 1 is next */
        q.give_back(std::move(shown));q.give_back(std::move(r.pixels));
        q.clear();int left=0;while(q.reuse())++left;assert(left==4);
    }
    for(double fps:{25.,27.,30.,35.,40.,50.}) {
        int before,after;double a=run(fps,.007,false,&before),b=run(fps,.007,true,&after);
        printf("%.0f fps: one picture per frame %.0f %% without pacing (still for up to %d), %.0f %% with (%d)\n",fps,100*a,before,100*b,after);
        assert(b>.97&&b>=a&&after<=1);
    }
    puts("xp-kit display pacing: passed");
}
