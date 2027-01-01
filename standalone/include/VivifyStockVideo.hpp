#pragma once
// Port of VivifyImprooved EnvironmentSyncController.VideoEntry and
// VideoPlayerSyncController (PC). No decoder proxy, URL fallback, audio/output
// rewrite, warmup player or manual texture copy belongs in this controller.
#include "VivifyTypes.hpp"
#include "VivifyVideoRecoveryR133.hpp"
#include "custom-types/shared/delegate.hpp"
namespace Vivify::StockVideo {
using Player=UnityEngine::Video::VideoPlayer;
using Handler=UnityEngine::Video::VideoPlayer_EventHandler;
using ErrorHandler=UnityEngine::Video::VideoPlayer_ErrorEventHandler;
inline bool Active(SyncedVideoPlayer const& v){return IsManagedAlive(v.player)&&v.player->get_isActiveAndEnabled();}
inline void Reset(SyncedVideoPlayer& v,float now){
  v.seekPending=false; v.prepareAttempts=0; v.nextPrepare=v.nextSeek=v.nextPlay=v.nextPoll=0;
  v.firstFrameDeadline=0;
  v.initialSeek=true;v.lastRate=v.lastNominal=v.lastSong=std::numeric_limits<float>::quiet_NaN();
  v.lastFrame=-1;v.lastFrameAdvance=now;v.graceUntil=now+2;v.lagSince=-1;v.catchingUp=false;
  v.lastPausedTarget=std::numeric_limits<double>::quiet_NaN();v.pausedSeeks=0;
  if(v.signals){v.signals->prepared=false;v.signals->seeked=false;v.signals->error=false;}
}
inline void Attach(SyncedVideoPlayer& v,Player* p,bool pooled,float start,bool firstFrameGrace=false){
  v.firstFrameGrace=firstFrameGrace;
  v.player=p; v.pooled=pooled; v.automatic=p->get_playOnAwake(); v.owned=pooled||v.automatic;
  
  if(pooled){v.origin=start;p->set_skipOnDrop(false);}
  else if(v.automatic){p->set_playOnAwake(false);if(p->get_isPlaying())p->Pause();}
  v.signals=std::make_shared<VideoSignals>(); auto weak=std::weak_ptr<VideoSignals>(v.signals);
  v.prepareHandler.emplace(custom_types::MakeDelegate<Handler*>(std::function<void(Player*)>([weak](Player*){if(auto s=weak.lock()){s->prepared=true;}})));
  v.seekHandler.emplace(custom_types::MakeDelegate<Handler*>(std::function<void(Player*)>([weak](Player*){if(auto s=weak.lock()){s->seeked=true;}})));
  v.errorHandler.emplace(custom_types::MakeDelegate<ErrorHandler*>(std::function<void(Player*,StringW)>([weak](Player*,StringW){if(auto s=weak.lock())s->error=true;})));
  if(v.prepareHandler)p->add_prepareCompleted(v.prepareHandler.ptr());
  if(v.seekHandler)p->add_seekCompleted(v.seekHandler.ptr());
  if(v.errorHandler)p->add_errorReceived(v.errorHandler.ptr());
}
inline void Observe(SyncedVideoPlayer& v,float song){if(!v.pooled&&v.automatic&&Active(v)&&!std::isfinite(v.origin))v.origin=song;}
inline void Pause(SyncedVideoPlayer& v){
  auto* p=v.player;if(!IsManagedAlive(p)||!v.owned)return;
  if(p->get_isPrepared()&&(p->get_isPlaying()||v.wasRunning)){
    if(!v.automatic&&!v.pooled&&!v.ended)v.resumeManual=true;
    p->Pause();
  }
  if(v.wasRunning)v.nextPlay=0;
  v.wasRunning=false;v.catchingUp=false;v.lagSince=-1;
}
inline void Stop(SyncedVideoPlayer& v,float now){
  if(!IsManagedAlive(v.player)||!v.owned||v.stopped)return;
  v.player->Stop();v.stopped=true;v.wasRunning=false;v.resumeManual=false;Reset(v,now);v.ended=false;
  if(!v.automatic&&!v.pooled){v.owned=false;v.origin=std::numeric_limits<float>::quiet_NaN();}
}
inline void Dispose(SyncedVideoPlayer& v,bool touchScene){
  // Late scene retirement must not touch dead native scene wrappers. Event
  // lambdas only carry weak references, so a delayed callback is harmless.
  v.signals.reset();
  if(touchScene&&IsManagedAlive(v.player)){
    try{if(v.prepareHandler)v.player->remove_prepareCompleted(v.prepareHandler.ptr());}catch(...){}
    try{if(v.seekHandler)v.player->remove_seekCompleted(v.seekHandler.ptr());}catch(...){}
    try{if(v.errorHandler)v.player->remove_errorReceived(v.errorHandler.ptr());}catch(...){}
    // Android-safe teardown, before output targets are destroyed.
    try{if(v.owned)v.player->Stop();}catch(...){}
  }
  v.player=nullptr;
}
inline void ConsumeSignals(SyncedVideoPlayer& v,float now){
  if(!v.signals)return;
  if(v.signals->prepared.exchange(false)){
    v.prepareAttempts=0;v.seekPending=false;v.initialSeek=true;v.nextSeek=0;
    v.lastRate=std::numeric_limits<float>::quiet_NaN();v.lastFrameAdvance=now;
  }
  if(v.signals->seeked.exchange(false)){
    v.seekPending=false;v.nextSeek=std::max(v.nextSeek,now+(v.pooled?0.f:.75f));
    v.graceUntil=std::max(v.graceUntil,now+1.f);v.lastFrameAdvance=now;
  }
  if(v.signals->error.exchange(false)){v.seekPending=false;v.initialSeek=true;v.nextSeek=now+1.5f;}
}
// Only restart a decoder whose Prepare has already timed out. No substitute
// player or texture, no changes to authored clip, render target or audio.
inline void RetryPrepare(SyncedVideoPlayer& v,float now){
  if(now<v.nextPrepare||v.prepareAttempts>=3)return;
  auto* p=v.player;
  if(v.prepareAttempts>0){p->Stop();v.seekPending=false;v.initialSeek=true;
    if(v.signals){v.signals->prepared=false;v.signals->seeked=false;v.signals->error=false;}}
  ++v.prepareAttempts;v.nextPrepare=now+8;p->Prepare();
}
// Pooled objects retain the original PC 200 ms resync rule, using a bounded
// timeout so a lost Android seek callback cannot permanently lock playback.
inline void TickPooled(SyncedVideoPlayer& v,float song,bool running,float nominal,bool stopped,float now){
  auto* p=v.player;if(!Active(v)){if(v.active)Pause(v);v.active=false;return;}
  if(!v.active){v.active=true;Reset(v,now);v.ended=false;}
  ConsumeSignals(v,now);
  if(stopped){Stop(v,now);return;}v.stopped=false;
  if(!p->get_isPrepared()){
    RetryPrepare(v,now);
    return;
  }
  v.prepareAttempts=0;
  if(v.seekPending&&now>=v.seekDeadline)v.seekPending=false;
  double length=p->get_length();bool loop=p->get_isLooping();
  auto pos=VideoRecoveryR133::Timeline(double(song-v.origin),length,loop,p->get_frameRate());
  double target=pos.target;
  if(VideoRecoveryR133::WaitForFirstFrame(v.firstFrameGrace,running,v.initialSeek,pos.ended,p->get_frame(),now,v.firstFrameDeadline)){
    if(v.firstFrameDeadline<=0)v.firstFrameDeadline=now+2.0f;
    if(!p->get_isPlaying()&&now>=v.nextPlay){p->Play();v.nextPlay=now+1;}
    v.wasRunning=true;return;
  }
  if(running && !pos.ended && v.initialSeek && p->get_frame()<0 && !p->get_isPlaying() && now>=v.nextPlay) {
    p->Play();v.nextPlay=now+1;v.wasRunning=true;v.nextSeek=std::max(v.nextSeek,now+.20f);return;
  }
  if((!v.ended||!pos.ended||v.initialSeek)&&!v.seekPending&&now>=v.nextSeek&&(v.initialSeek||(running&&!v.wasRunning)||std::abs(VideoRecoveryR133::Drift(target,p->get_time(),length,loop))>.2)){
    if(p->get_canSetPlaybackSpeed()&&nominal>0)p->set_playbackSpeed(nominal);
    if(p->get_canSetTime()){v.seekPending=true;v.seekDeadline=now+3;v.nextSeek=now+.10f;p->set_time(target);}
    v.initialSeek=false;
  }
  v.ended=pos.ended;
  if(running&&!pos.ended){if(!p->get_isPlaying()&&now>=v.nextPlay){v.nextPlay=now+1;p->Play();}v.wasRunning=true;}
  else Pause(v);
}
inline void Tick(SyncedVideoPlayer& v,float song,bool running,float nominal,bool stopped,float now){
  
  auto* p=v.player;if(!IsManagedAlive(p)||!std::isfinite(song))return;
  if(v.pooled){TickPooled(v,song,running,nominal,stopped,now);return;}
  if(!Active(v)){
    Pause(v);if(v.active){Reset(v,now);v.ended=false;}v.active=false;return;
  }
  if(!v.active){v.active=true;Observe(v,song);Reset(v,now);}
  if(!v.automatic&&!v.owned){
    if(!p->get_isPlaying())return;v.owned=true;
    double presented=p->get_time();v.origin=song-static_cast<float>(std::isfinite(presented)?std::max(0.,presented):0.);
    v.ended=false;Reset(v,now);
  }
  if(stopped){Stop(v,now);return;}v.stopped=false;
  ConsumeSignals(v,now);
  if(!v.automatic&&running&&v.wasRunning&&!p->get_isPlaying()&&!v.resumeManual&&!v.seekPending&&now>v.graceUntil){
    v.owned=false;v.origin=std::numeric_limits<float>::quiet_NaN();v.wasRunning=false;return;
  }
  if(!p->get_isPrepared()){
    if(!running)Pause(v);
    RetryPrepare(v,now);
    return;
  }
  v.prepareAttempts=0;
  double target=std::max(0.,double(song-v.origin)), length=p->get_length();
  bool known=length>0&&std::isfinite(length), looping=p->get_isLooping(), ended=known&&!looping&&target>=length;
  if(known&&looping)target=std::fmod(target,length);
  else if(ended){double fps=p->get_frameRate();target=std::max(0.,length-(fps>0?1./fps:.04));}
  // Some Android decoders do not emit a first frame until Play has been issued.
  // Avoid starting with a seek on an unstarted decoder. Never take over a manual player.
  if(VideoRecoveryR133::WaitForFirstFrame(v.firstFrameGrace&&v.automatic,running,v.initialSeek,ended,p->get_frame(),now,v.firstFrameDeadline)){
    if(v.firstFrameDeadline<=0)v.firstFrameDeadline=now+2.0f;
    if(!p->get_isPlaying()&&now>=v.nextPlay){p->Play();v.nextPlay=now+1;}
    v.wasRunning=true;return;
  }
  if(running && v.automatic && !ended && v.initialSeek && p->get_frame()<0 && !p->get_isPlaying() && now>=v.nextPlay) {
    p->Play();v.nextPlay=now+1;v.wasRunning=true;v.nextSeek=std::max(v.nextSeek,now+.20f);return;
  }
  bool becameRunning=running&&!v.wasRunning;
  bool rateChanged=!std::isfinite(v.lastNominal)||std::abs(nominal-v.lastNominal)>.01f;
  bool jumped=std::isfinite(v.lastSong)&&(song<v.lastSong-.05f||song-v.lastSong>std::max(.35f,(now-v.lastWall)*std::max(1.f,nominal)*3+.1f));
  v.lastSong=song;v.lastWall=now;
  if(rateChanged){v.lastNominal=nominal;v.catchingUp=false;v.lagSince=-1;}
  if(v.seekPending&&now>=v.seekDeadline){v.seekPending=false;v.initialSeek=true;v.nextSeek=now+.75f;v.graceUntil=now+1;}
  if(jumped||becameRunning||rateChanged||now>=v.nextPoll){
    v.nextPoll=now+.10f;auto frame=p->get_frame();double presented=p->get_time();if(!std::isfinite(presented))presented=target;
    if(frame>=0&&frame!=v.lastFrame){v.lastFrame=frame;v.lastFrameAdvance=now;}
    double drift=target-presented;
    if(known&&looping){drift=std::fmod(drift,length);if(drift>length*.5)drift-=length;if(drift< -length*.5)drift+=length;}
    double difference=std::abs(drift);bool fast=nominal>=1.5f;double tolerance=fast?.85:.30;
    if(running&&!ended&&difference>tolerance){if(v.lagSince<0)v.lagSince=now;}else v.lagSince=-1;
    bool healthy=frame>=0&&now-v.lastFrameAdvance<1.5f;
    if(running&&!ended&&!fast&&p->get_canSetPlaybackSpeed()&&healthy&&!v.seekPending&&now>=v.graceUntil&&drift>.25&&drift<1.5)v.catchingUp=true;
    if(!running||ended||fast||drift<.10||drift>1.5||!healthy||jumped)v.catchingUp=false;
    if(running){v.pausedSeeks=0;v.lastPausedTarget=std::numeric_limits<double>::quiet_NaN();}
    else if(!std::isfinite(v.lastPausedTarget)||std::abs(target-v.lastPausedTarget)>.05){v.pausedSeeks=0;v.lastPausedTarget=target;}
    bool persistent=running&&!v.catchingUp&&v.lagSince>=0&&now-v.lagSince>=(fast?1.f:.4f);
    bool stalled=running&&!ended&&p->get_isPlaying()&&now-v.lastFrameAdvance>(fast?4.f:3.f)&&difference>tolerance;
    bool urgent=v.initialSeek||jumped||becameRunning;
    bool needs=(!v.ended||!ended||v.initialSeek||jumped)&&(urgent?difference>.07||(frame<0&&target>.07):!running?difference>.10&&v.pausedSeeks<2:now>=v.graceUntil&&(persistent||stalled));
    if(needs&&!v.seekPending&&now>=v.nextSeek&&(running||v.pausedSeeks<2)){
      if(p->get_canSetTime()){
        v.seekPending=true;v.initialSeek=false;v.seekDeadline=now+(fast?5:3);v.nextSeek=now+(fast?2:1);v.graceUntil=now+(fast?3:2);
        v.lastFrameAdvance=now;v.lagSince=-1;v.catchingUp=false;if(!running)++v.pausedSeeks;p->set_time(target);
      }else v.initialSeek=false;
    }else if(urgent&&!needs)v.initialSeek=false;
  }
  if(nominal>0){
    float requested=v.catchingUp?std::min(2.f,nominal+.15f):nominal;
    if(p->get_canSetPlaybackSpeed()&&(!std::isfinite(v.lastRate)||std::abs(v.lastRate-requested)>.001f||std::abs(p->get_playbackSpeed()-requested)>.001f)){
      p->set_playbackSpeed(requested);v.lastRate=requested;
    }
    bool drop=nominal>1.05f||v.catchingUp;
    if(p->get_canSetSkipOnDrop()&&p->get_skipOnDrop()!=drop)p->set_skipOnDrop(drop);
  }
  v.ended=ended;
  if(running&&!ended){
    if(!p->get_isPlaying()&&now>=v.nextPlay&&(v.automatic||v.resumeManual||v.seekPending)){
      v.nextPlay=now+(nominal>=1.5f?2:1);p->Play();v.graceUntil=std::max(v.graceUntil,now+1.5f);v.lastFrameAdvance=now;v.resumeManual=false;
    }else if(p->get_isPlaying())v.resumeManual=false;
    v.wasRunning=true;
  }else Pause(v);
}
}
