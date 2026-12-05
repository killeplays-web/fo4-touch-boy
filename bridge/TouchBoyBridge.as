package
{
	import flash.display.DisplayObject;
	import flash.display.DisplayObjectContainer;
	import flash.display.MovieClip;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.utils.Dictionary;
	import flash.events.Event;
	import flash.events.MouseEvent;
	import flash.geom.Point;
	import flash.geom.Rectangle;
	import flash.text.TextField;
	import flash.utils.getQualifiedClassName;
	import flash.utils.getTimer;

	// FO4 Touch Boy - Flash half.
	//
	// Loaded by the F4SE plugin into every touch-enabled menu (a Loader named "TouchBoyLoader" on the
	// menu's root). The plugin turns finger input into gestures and calls onTouch(kind, ...):
	//   begin      finger down          -> pick the scrollable thing under (or nearest to) the finger
	//   dragStart  became a drag        -> from now on the click at release is swallowed
	//   drag       finger moved dx, dy  -> scroll the picked list / text
	//   end        finger up, velocity  -> momentum scrolling
	//   tap        quick press          -> nothing extra: the game's own click already happened
	//   longPress  finger held          -> reserved
	//
	// Nothing here depends on a menu's instance names. Any object with scrollPosition/maxScrollPosition
	// (vanilla BSScrollingList and lists derived from it, which includes most UI mods and PipboyTabs
	// content) or a TextField with more than one scroll line is scrollable. Anything else under the finger
	// gets mouse-wheel events, which most custom Scaleform lists already handle.
	public class TouchBoyBridge extends MovieClip
	{
		private static const MAX_DEPTH:int = 16;
		private static const DEFAULT_ROW:Number = 28;
		private static const MIN_FLING:Number = 300;    // stage px/s needed to start momentum
		private static const STOP_FLING:Number = 25;    // momentum ends below this
		private static const CLICK_PRIORITY:int = 1000; // ahead of other bridges' capture listeners

		private var host:Object;
		private var listenerStage:Stage;
		private var disposed:Boolean=false;
		private var releasePending:Boolean=false;
		private var releasedAt:int=0;
		private var helper:Object;
		private var friction:Number = 16.0;
		private var pendingScroll:Number=0;
		private var flingUntil:int=0;
		private var flingRemaining:Number=0;
		private var tradeAtDown:Object=null;
		private var headerButton:Object;
		private var verbose:Boolean = true;
		private var pipboyTabsCompatibility:Boolean=true;
		private var continuousTabSwipe:Boolean=true;
		private var slide:PipboySlide;
		private var controllerStyle:Boolean=true;
		private var perkGesture:Object;
		private var menuGesture:Object;
		private var promptAtDown:Object;
		private var confirmationAtDown:Object;
		private var confirmationCaptured:Boolean=false;
		private var confirmationChoice:Object;
		private var previewInspectAtDown:Object;
		private var nativePreviewSelection:Object;
		private var targetPage:DisplayObjectContainer;
		private var customPipTabAtDown:Object;
		private var confirmationInvalidated:Boolean=false;

		private var target:Object = null;     // what this gesture scrolls
		private var targetKind:int = 0;       // 1 list, 2 text, 3 wheel
		private var targetObj:DisplayObject = null;
		private var accum:Number = 0;         // stage px not yet turned into rows/lines
		private var rowPx:Number = DEFAULT_ROW;
		private var swallowClick:Boolean = false;
		private var velocity:Number = 0;      // momentum, stage px/s (finger direction)
		private var lastFrame:int = 0;
		private var scale:Number = 1;
		private var candidates:int = 0;
		private var headerKind:int=0;
		private var headerAtDown:Object;
				private var navStart:Point;
		private var navPage:Object;
		private var navAxis:int=0;
		private var navDX:Number=0,navDY:Number=0;
		private var navStartMs:int=0;
		private var navCommitted:Boolean=false;
		private var navRepeatRoot:Object;
		private var navRepeatPage:int=-1;
		private var navRepeatX:Number=0,navRepeatY:Number=0;
		private var navRepeatMs:int=0;
		private var navRepeatBlocked:Boolean=false;
		private var bookStart:Object;
		private var bookOutside:Boolean=false;
		private var newAtDown:Object;
        private var statAtDown:Object;
        private var statRoute:Object;
		private var quantityDrag:Object;
        private var quantityPending:Point;
        private var listTapScope:Object;
        private var listAtDown:Object;
		private var mapTarget:Object;
		private var mapPoints:Object={};
		private var mapCount:int=0;
		private var mapPeak:int=0;
		private var mapPinchBefore:Point;
		private var mapPinchAfter:Point;
		private var mapPinchDelta:Number=0;
        private var mapGesturePage:Object;
        private var mapGestureParent:DisplayObject;
        private var mapTripleAnchor:Point;
        private var mapTripleAllowed:Boolean=false;
		private var mapZoomChanged:Boolean=false;
		private var mapSoundGuardFailed:Boolean=false;
		private var mapSoundRestoreFailed:Boolean=false;
		
		private var mapLastNativeZoom:int=-10000;
		private var mapMoved:Boolean=false;
		private var mapStart:int=0;
		private var mapTapPoint:Point;
		private var mapCenterJob:Object;
		private var mapTapHolder:Object;
		private var mapTapTime:int=0;
		private var barterSwipe:Object;
		private var inventoryFocusChanged:Boolean=false;
		private var mapDialogAtDown:Object;
		private var mapDialogOutside:Boolean=false;
		private var mapMask:DisplayObject;
		private var mapBlocked:Boolean=false;
		private var promptCapture:Object;
		private var promptOrigin:Point;
		private var promptStick:String="";
		private var promptRadius:Number=40;
		private var showTouchProbe:Boolean=false;
		private var probe:Sprite;
		private var probeUntil:int=0;
		private var quantityGesture:Object;
		private var quantitySliderCaptured:Boolean=false;
		private var seenQuantity:Dictionary=new Dictionary(true);
		private var quantitySeen:Boolean=false;

		public function TouchBoyBridge()
		{
			super();
			mouseEnabled = false;
			mouseChildren = false;
			if (stage) {
				init();
			} else {
				addEventListener(Event.ADDED_TO_STAGE, init);
			}
		}

		private function init(a_event:Event = null):void
		{
			removeEventListener(Event.ADDED_TO_STAGE, init);
			if(disposed || listenerStage || !stage) return;
			listenerStage=stage;
            // Loader is inserted into the movie root by the native bridge.
            // The first stage child can instead be a wrapper in custom menus.
            var injectedRoot:DisplayObject=parent?parent.parent:null;
			host = injectedRoot && "f4se" in injectedRoot?injectedRoot:(stage.numChildren ? stage.getChildAt(0) : null);
			try {
				helper = host["f4se"]["plugins"]["FO4TouchBoy"];
				var s:Object = helper.GetSettings();
				friction = Math.max(12,Math.min(40,Number(s.flingFriction) || friction));
				verbose = Boolean(s.logInput);
				showTouchProbe=Boolean(s.showTouchProbe);
				if("pipboyTabsCompatibility" in s) pipboyTabsCompatibility=Boolean(s.pipboyTabsCompatibility);
				if("continuousTabSwipe" in s) continuousTabSwipe=Boolean(s.continuousTabSwipe);
				if("controllerStyle" in s) controllerStyle=Boolean(s.controllerStyle);
				if("slideEnabled" in s) {
					slide=new PipboySlide(this,log,slideModelOffset);
					slide.syncPreview=Boolean(s.slideSyncPreview);
					slideTiming=verbose;
					slide.enabled=Boolean(s.slideEnabled);
					slide.mainPages=Boolean(s.slideMainPages);
					slide.subtabs=Boolean(s.slideSubtabs);
					slide.follow=Boolean(s.slideFollow);
					slide.snapshots=Boolean(s.slideSnapshots);
					slide.duration=int(Math.max(100,Math.min(400,Number(s.slideDurationMs)||300)));
				}
			} catch (e:Error) {
				helper = null;
			}
			listenerStage.addEventListener(MouseEvent.CLICK, guardClick, true, CLICK_PRIORITY, true);
			listenerStage.addEventListener("BSScrollingList::itemPress", guardClick, true, CLICK_PRIORITY, true);
			addEventListener(Event.ENTER_FRAME, onFrame);
			addEventListener(Event.REMOVED_FROM_STAGE, dispose);
			log("ready in " + (host ? getQualifiedClassName(host) : "?") + " stage " + stage.stageWidth + "x" + stage.stageHeight);
		}

		private function releaseScroll():void
		{
			velocity=pendingScroll=flingRemaining=accum=0;
			target=null;targetObj=null;targetKind=0;targetPage=null;
		}

		// Retain only the scroll target during the bounded fling. Tap
		// candidates must survive End -> Tap in the same native dispatch.
		private function releaseGesture(keepFling:Boolean=false):void
		{
			clearPromptCapture();
			perkGesture=null;menuGesture=null;promptAtDown=null;quantityDrag=null;quantityPending=null;quantityGesture=null;quantitySliderCaptured=false;
            listTapScope=null;listAtDown=null;
			headerButton=null;headerKind=0;headerAtDown=null;tradeAtDown=null;customPipTabAtDown=null;nativePreviewSelection=null;
			navStart=null;navPage=null;navAxis=0;navDX=navDY=0;navCommitted=false;
			bookStart=null;bookOutside=false;newAtDown=null;statAtDown=null;barterSwipe=null;inventoryFocusChanged=false;
			mapDialogAtDown=null;mapDialogOutside=false;resetNavRepeat();
			confirmationAtDown=null;confirmationChoice=null;confirmationCaptured=false;confirmationInvalidated=false;previewInspectAtDown=null;
			if(!keepFling || velocity==0) releaseScroll();
			releasePending=false;
			swallowClick=false;
		}
		private function resetSession(clearSlides:Boolean=true,preserveMotion:Boolean=false):void
		{
			if(slide && !preserveMotion) {if(clearSlides) slide.reset();else slide.cancel();}
			cancelMapCenter();clearMap();resetMapTap();releaseGesture();
            // The raw gesture recognizer sends cancel before a swipe. That is
            // not a new menu session: preserve an in-flight navigation lease.
            statRoute=null;
            if(clearSlides) {clearNavigationLease();pageTrace=null;finishInventoryArrival();arrivalRoot=null;arrivalMain=-1;arrivalPage=null;arrivalIntent=null;}
			seenQuantity=new Dictionary(true);quantitySeen=false;
			if(probe) probe.visible=false;
		}
		private function dispose(a_event:Event):void
		{
			if(disposed) return;
			disposed=true;
			removeEventListener(Event.ADDED_TO_STAGE,init);
			removeEventListener(Event.ENTER_FRAME,onFrame);
			removeEventListener(Event.REMOVED_FROM_STAGE,dispose);
			// stage can already be null on REMOVED_FROM_STAGE.
			if(listenerStage) {
				listenerStage.removeEventListener(MouseEvent.CLICK,guardClick,true);
				listenerStage.removeEventListener("BSScrollingList::itemPress",guardClick,true);
			}
			listenerStage=null;
			try {resetSession();}
			finally {
				if(probe && probe.parent==this) removeChild(probe);
				probe=null;host=null;helper=null;
			}
		}

		private var slideTiming:Boolean=false;
		private var timingLast:int=-1,timingIntervals:int=0,timingElapsed:int=0,timingMax:int=0;
		private function recordSlideTiming(active:Boolean):void {
			if(!slideTiming) return;
			if(active) {
				var tick:int=getTimer();
				if(timingLast>=0) {
					var gap:int=tick-timingLast;
					if(gap>=0) {++timingIntervals;timingElapsed+=gap;timingMax=Math.max(timingMax,gap);}
				}
				timingLast=tick;
				return;
			}
			if(timingIntervals>0 && timingElapsed>0 && stage && helper && "SlideTiming" in helper)
				try {helper.SlideTiming(timingIntervals,timingElapsed,timingMax,stage.frameRate);} catch(ignore:Error) {}
			timingLast=-1;timingIntervals=timingElapsed=timingMax=0;
		}

		private function slideModelOffset(fraction:Number,recede:Number):void
		{
			if(helper && "SlideModelOffset" in helper) helper.SlideModelOffset(fraction,recede);
		}
		private function log(a_text:String):void
		{
			if (verbose && helper) {
				try {
					helper.Log(a_text);
				} catch (e:Error) {
				}
			}
		}

		private function menuRoot():Object
		{
			try { if(host && "Menu_mc" in host && host.Menu_mc) return host.Menu_mc; } catch(e:Error) {}
			return host;
		}

		private function visibleHit(o:DisplayObject,p:Point):Boolean
		{
			if(!o || !o.stage || !o.getBounds(stage).contains(p.x,p.y)) return false;
			for(var q:DisplayObject=o;q;q=q.parent) if(!q.visible || q.alpha<=0) return false;
			return true;
		}

		// The uploaded NewInventoryTabBridge listens for the real Bethesda
		// TabClicked CustomEvent in stage capture phase. A direct TryToSetTab
		// call bypasses it. Let the existing mod/game handlers decide ownership.
		private function dispatchHeaderTab(hdr:Object,index:int,main:Boolean=false):Boolean
		{
			var display:DisplayObject=hdr as DisplayObject;
			if(!display || !display.stage) return false;
			var domain:Object=display.loaderInfo.applicationDomain;
			if(!domain || !domain.hasDefinition("Shared.CustomEvent")) return false;
			var ce:Class=domain.getDefinition("Shared.CustomEvent") as Class;
			if(!ce) return false;
			// -1 is the real virtual NEW edge sentinel (uint.MAX_VALUE).
			display.dispatchEvent(new ce(main?"Pipboy_Header::PageClicked":"Pipboy_Header::TabClicked",uint(index),true,true));
			log("PipboyTabs compatibility: native "+(main?"page":"tab")+" event "+index);
			return true;
		}
		// Expand live label bounds in stage units, never in client pixels.
		// Actual text hits beat padded hits, and adjacent rows share their gap.
		private function headerLabelBounds(o:TextField):Rectangle
		{
			if(!o || !o.stage || !o.text || !o.text.replace(/^\s+|\s+$/g,"").length) return null;
			for(var n:DisplayObject=o;n;n=n.parent) if(!n.visible || n.alpha<=0) return null;
			var r:Rectangle=o.getBounds(stage);
			return r.width>0 && r.height>0?r:null;
		}

		private function isNewLabel(o:TextField):Boolean
		{
			return o && o.text.replace(/^\s+|\s+$/g,"").toUpperCase().replace(/^\$/,"")=="NEW";
		}
		private function nativeNewIndex(root:Object):int
		{
			var page:Object=currentPipboyPage();
			return tabIndexForLabel(page,"NEW");
		}

		private function headerHit(p:Point,activate:Boolean,capture:Boolean=false):int
		{
			var root:Object=menuRoot();
			if(!root || !("Header_mc" in root) || !("DataObj" in root) || !root.DataObj || !(root.TryToSetPage is Function) || !(root.TryToSetTab is Function)) return 0;
			var hdr:Object=root.Header_mc;
			if(!hdr) return 0;
			var main:Array=[],sub:Array=[];
			var names:Array=["STAT_tf","INV_tf","DATA_tf","MAP_tf","RADIO_tf"];
			var o:TextField,r:Rectangle,i:int;
			if("PageHeader_mc" in hdr && hdr.PageHeader_mc is DisplayObjectContainer) {
				for(i=0;i<names.length;++i) {
					o=DisplayObjectContainer(hdr.PageHeader_mc).getChildByName(names[i]) as TextField;
					r=headerLabelBounds(o);
					if(r) main.push({kind:1,index:i,field:o,bounds:r});
				}
			}
			if("TabHeader_mc" in hdr && hdr.TabHeader_mc && "AlphaHolder" in hdr.TabHeader_mc && hdr.TabHeader_mc.AlphaHolder is DisplayObjectContainer) {
				names=["LeftTwo","LeftOne","Selected","RightOne","RightTwo"];
				for(i=0;i<names.length;++i) {
					var holder:Object=DisplayObjectContainer(hdr.TabHeader_mc.AlphaHolder).getChildByName(names[i]);
					o=holder && "textField_tf" in holder?holder.textField_tf as TextField:null;
					r=headerLabelBounds(o);
					if(r) sub.push({kind:2,index:i,field:o,bounds:r,isNew:pipboyTabsCompatibility && isNewLabel(o) && "DataObj" in root && root.DataObj && int(root.DataObj.CurrentPage)==1});
				}
			}
            // Only the five known moving header slots get padded hitboxes.
            // Separately injected NEW controls must win by their actual bounds.
			var best:Object=null,bestScore:Number=Number.POSITIVE_INFINITY;
			for each(var c:Object in main.concat(sub)) {
				r=c.bounds;
				var selected:Boolean=("DataObj" in root && root.DataObj) &&
					(c.kind==1?int(root.DataObj.CurrentPage)==c.index:c.index==2);
				var padX:Number=selected?0:(c.isNew?12:0);
				if(p.x<r.left-padX || p.x>r.right+padX) continue;
				var exact:Boolean=r.contains(p.x,p.y);
				var top:Number=r.top-(selected?3:(c.isNew?18:12))-(c.kind==1?r.height*.20:0),bottom:Number=r.bottom+(selected?3:(c.kind==1?32:(c.isNew?24:16)));
				var other:Array=c.kind==1?sub:main;
				for each(var adjacent:Object in other) {
					var q:Rectangle=adjacent.bounds;
					// A subtab only blocks the extra downward reach in its own horizontal lane.
					if(p.x<q.left || p.x>q.right) continue;
					if(c.kind==1 && q.top>=r.bottom) {
						bottom=Math.min(bottom,r.bottom+16,(r.bottom+q.top)*0.5);
					} else if(c.kind==2 && q.bottom<=r.top) {
						top=Math.max(top,(q.bottom+r.top)*0.5);
					}
				}
				if(!exact && (p.y<top || p.y>bottom)) continue;
				var d:Number=Math.max(r.top-p.y,p.y-r.bottom,0);
				// Closest real label wins; prefer exact hits regardless of padding.
				var score:Number=(exact?0:1000)+(selected?8:0)+d+Math.abs(p.y-(r.top+r.bottom)*0.5)*0.01+
					Math.abs(p.x-(r.left+r.right)*0.5)*0.001;
				if(score<bestScore) {best=c;bestScore=score;}
			}
			if(best) {
				if(capture) headerAtDown={field:best.field,kind:best.kind,index:best.index,root:root,
					page:root.DataObj?root.DataObj.CurrentPage:-1,tab:root.DataObj?root.DataObj.CurrentTab:-1,label:best.field.text};
				if(activate) {
					if(controllerStyle && (!headerAtDown || headerAtDown.field!==best.field || headerAtDown.root!==root ||
						headerAtDown.kind!=best.kind || headerAtDown.index!=best.index || headerAtDown.label!=best.field.text ||
						!root.DataObj || headerAtDown.page!=root.DataObj.CurrentPage || headerAtDown.tab!=root.DataObj.CurrentTab)) return int(best.kind);
                    if(!navAllowed() || confirmationState() || statRoute || navBusy(root)) return int(best.kind);
					o=best.field as TextField;
					if(best.kind==1) {
                        if(int(root.DataObj.CurrentPage)==best.index) return 1;
                        var pageDelta:int=int(best.index)-int(root.DataObj.CurrentPage);
                        var pageDir:int=pageDelta>0?1:-1;
                        var pageAnimated:Boolean=slide!=null && !(Math.abs(pageDelta)==1 && nativeMainBoundary(root,pageDir));
                        if(slide) {
                            if(pageAnimated) slide.prepare(root,currentPipboyPage(),pageDir,true,"",int(best.index));
                            else slide.reset();
                        }
                        if(int(best.index)==1) expectInventory(root);
                        markNavigation(root,true);
                        var pageSent:Boolean=true;
						if(!pipboyTabsCompatibility) root.TryToSetPage(best.index);
						else if(!dispatchHeaderTab(hdr,best.index,true)) {
                            if(o.hasEventListener(MouseEvent.CLICK)) o.dispatchEvent(new MouseEvent(MouseEvent.CLICK,true,true));
                            else {clearNavigationLease();pageSent=false;}
                        }
                        if(pageAnimated) slide.accepted(pageSent);
					} else if("DataObj" in root && root.DataObj) {
						var index:int=best.isNew?nativeNewIndex(root):int(root.DataObj.CurrentTab)+int(best.index)-2;
						if(best.isNew && index<0 && pipboyTabsCompatibility) {
							// This installed bridge exposes virtual NEW only in LeftOne
							// on native WEAPONS (0); Selected NEW must not advance.
							var selectedNew:Boolean=best.index==2 || (o.parent && o.parent.name=="Selected");
							if(!selectedNew && best.index==1 && int(root.DataObj.CurrentTab)==0 &&
                                helper && helper.PressPrompt("T",true)) {
                                markNavigation(root,false);
                                log("NEW: verified left slot -> native D-pad left");
                            }
							else log("NEW: virtual tap consumed (selected or input busy)");
							return 2;
						}
						if(pipboyTabsCompatibility) {
                            if(best.isNew && index>=0 && best.index!=2) {
                                var newPage:Object=currentPipboyPage();
                                if(newPage && newPage.CanSwitchTabs is Function && newPage.CanSwitchTabs(index)) {
                                    markNavigation(root,false);
                                    if(!dispatchHeaderTab(hdr,index)) clearNavigationLease();
                                }
                                return 2;
                            }
                            var offset:int=int(best.index)-2;
                            if(offset==0) return 2;
                            var route:Object=subRoute(root,currentPipboyPage(),offset);
                            if(route.allowed && route.exact && !navBusy(root)) {
                                if(slide) slide.prepare(root,currentPipboyPage(),offset>0?1:-1,false,route.to,int(route.index));
                                markNavigation(root,false);
                                var tabSent:Boolean=dispatchHeaderTab(hdr,route.index);
                                if(!tabSent) clearNavigationLease();
                                if(slide) slide.accepted(tabSent);
                            }
                            else if(route.allowed && Math.abs(offset)==1) changeTab(offset,false);
                            // Do not synthesize guessed multi-step indexes on virtual tabs.
						} else {
                            var nativePage:Object=currentPipboyPage();
                            if(index>=0 && nativePage && "TabNames" in nativePage && nativePage.TabNames &&
                                index<nativePage.TabNames.length && labelKey(nativePage.TabNames[index]).length)
                            {
                                var nativeDelta:int=index-int(root.DataObj.CurrentTab);
                                if(nativeDelta==0) return 2;
                                if(slide) slide.prepare(root,currentPipboyPage(),nativeDelta>0?1:-1,false,labelKey(nativePage.TabNames[index]),index);
                                markNavigation(root,false);
                                root.TryToSetTab(index);
                                if(slide) slide.accepted(true);
                            }
                        }
					}
				}
				return int(best.kind);
			}
			// Keep non-click header capture for existing custom header layouts.
			if(!activate && "TabHeader_mc" in hdr && visibleHit(hdr.TabHeader_mc as DisplayObject,p)) return 2;
			if(!activate && "PageHeader_mc" in hdr && visibleHit(hdr.PageHeader_mc as DisplayObject,p)) return 1;
			return 0;
		}

		// Use the native live page and tab data, never a fixed vanilla tab count.
		private function navAllowed():Boolean
		{
			var root:Object=menuRoot(),page:Object=currentPipboyPage();
			if(!root || !page || !("DataObj" in root) || !root.DataObj ||
				!("TryToSetTab" in root) || !("TryToSetPage" in root) || activeQuantity()) return false;
			if("ModalFadeRect_mc" in page && page.ModalFadeRect_mc && page.ModalFadeRect_mc.visible) return false;
			if("MessageHolder_mc" in page && page.MessageHolder_mc && page.MessageHolder_mc.visible) return false;
			if("MessageBoxIsActive" in root && root.MessageBoxIsActive) return false;
			if("CanSwitchFromCurrentPage" in page && page.CanSwitchFromCurrentPage is Function && !page.CanSwitchFromCurrentPage()) return false;
			if("CanLowerPipboy" in page && page.CanLowerPipboy is Function && !page.CanLowerPipboy()) return false;
			return true;
		}
		private function navCanStart(p:Point):Boolean
		{
			// Explicit controls own the complete contact, not just its final tap.
            if(!navAllowed() || confirmationState() || promptAt(host as DisplayObjectContainer,p) || currentMap(p)) return false;
            if(statShortcut(p) || newTabAt(p) || customPipTab(p)) return false;
            return true;
		}
		private function resetNavRepeat():void
		{
			navRepeatRoot=null;navRepeatPage=-1;navRepeatX=navRepeatY=0;
			navRepeatMs=0;navRepeatBlocked=false;
		}
		private function beginNavRepeat(p:Point):void
		{
			if(!continuousTabSwipe) return;
			var root:Object=menuRoot();
			if(!root || !("DataObj" in root) || !root.DataObj) return;
			navRepeatRoot=root;navRepeatPage=int(root.DataObj.CurrentPage);
			navRepeatX=p.x;navRepeatY=p.y;navRepeatMs=getTimer();
		}
		private function repeatNavigation(p:Point,dx:Number):void
		{
			if(!continuousTabSwipe || navRepeatBlocked || !navRepeatRoot) return;
			var root:Object=menuRoot();
			if(root!=navRepeatRoot || !("DataObj" in root) || !root.DataObj ||
				int(root.DataObj.CurrentPage)!=navRepeatPage || !navAllowed()) {
				navRepeatBlocked=true;navRepeatRoot=null;return;
			}
			// Distance from the last accepted step, not time held or total
			// distance from touch-down. Reversal naturally works in either direction.
			var x:Number=p.x-navRepeatX,y:Number=p.y-navRepeatY;
			var threshold:Number=Math.max(76,stage.stageWidth*.09);
			if(!isFinite(x) || !isFinite(y) || Math.abs(dx)<.5 ||
				Math.abs(x)<threshold || Math.abs(x)<1.5*Math.abs(y) ||
				x*dx<=0 || getTimer()-navRepeatMs<100) return;
			if(changeTab(x<0?1:-1,false)) {
				navRepeatX=p.x;navRepeatY=p.y;navRepeatMs=getTimer();
				log("navigation: continuous subtab step");
			}
		}

        // The five visible header slots are a moving window, not a five-tab limit.
        // A visible label can be virtual (NEW, PBT), and a native index can be
        // stale while a mod's header redraw is pending. Do not invent an index.
        private function slotField(root:Object,offset:int):TextField {
            try {
                var names:Array=["LeftTwo","LeftOne","Selected","RightOne","RightTwo"];
                if(offset<-2 || offset>2) return null;
                var strip:DisplayObjectContainer=root.Header_mc.TabHeader_mc.AlphaHolder as DisplayObjectContainer;
                var holder:Object=strip?strip.getChildByName(names[offset+2]):null;
                return holder && "textField_tf" in holder?holder.textField_tf as TextField:null;
            } catch(ignore:Error) {return null;}
            return null;
        }
        private function tabLabel(tf:TextField):String {
            if(!headerLabelBounds(tf)) return "";
            return labelKey(tf.text);
        }
        private function labelKey(value:*):String {
            if(value===null || value===undefined) return "";
            return String(value).replace(/^\s+|\s+$/g,"").replace(/^\$/,"").toUpperCase();
        }
        private function tabIndexForLabel(page:Object,label:String):int {
            if(!page || !("TabNames" in page) || !page.TabNames || !label.length) return -1;
            var names:Object=page.TabNames,found:int=-1;
            if(names.length>256) return -1;
            for(var i:int=0;i<names.length;++i) {
                if(labelKey(names[i])!=label &&
                    !(inventoryCategory(label).length && inventoryCategory(names[i])==inventoryCategory(label))) continue;
                if(found>=0) return -1; // ambiguous label
                found=i;
            }
            return found;
        }
        private function subRoute(root:Object,page:Object,offset:int):Object {
            var selected:TextField=slotField(root,0),neighbor:TextField=slotField(root,offset);
            if(!selected || !neighbor) return {known:false,allowed:true};
            var from:String=tabLabel(selected),to:String=tabLabel(neighbor);
            if(!from.length) return {known:false,allowed:true};
            if(!to.length || from==to) return {known:true,allowed:false};
            var index:int=tabIndexForLabel(page,to),current:int=tabIndexForLabel(page,from);
            // Only use an explicit index when both sides agree with live game state.
            // Virtual tabs and translated labels use the mod's normal controller path.
            var exact:Boolean=current>=0 && current==int(root.DataObj.CurrentTab) &&
                index>=0 && index==current+offset &&
                (!(page.CanSwitchTabs is Function) || page.CanSwitchTabs(index));
            return {known:true,allowed:true,from:from,to:to,index:index,exact:exact,field:neighbor};
        }
        private var pendingNavRoot:Object=null;
        // Coalesce an asynchronously initialized inventory tab on arrival.
        // No new navigation is issued; the owning mod still chooses its tab.
        private var arrivalRoot:Object=null;
        private var arrivalMain:int=-1;
        private var arrivalPage:DisplayObjectContainer=null;
        private var arrival:Object=null;
        private var arrivalIntent:Object=null;
        private function expectInventory(root:Object):void {
            if(pipboyTabsCompatibility && slide && slide.enabled)
                arrivalIntent={root:root,at:getTimer()};
        }
        private function arrivalListState(root:Object,page:DisplayObjectContainer):Object {
            var tf:TextField=slotField(root,0),label:String=tf?labelKey(tf.text):"";
            if(!tf || !tf.stage || !label.length || !page || !page.stage ||
                !("TabNames" in page) || !Object(page).TabNames) return null;
            var names:Object=Object(page).TabNames,index:int=int(root.DataObj.CurrentTab);
            var nativeLabel:String=index>=0 && index<names.length?labelKey(names[index]):"";
            if(label!="NEW" && (!nativeLabel.length ||
                (nativeLabel!=label && !(inventoryCategory(nativeLabel).length &&
                    inventoryCategory(nativeLabel)==inventoryCategory(label))))) return null;
            var list:Object=childNamed(page,"List_mc");
            if(!list || !listCapable(list) || !shown(list as DisplayObject) ||
                list.disableInput || list.disableSelection || !("entryList" in list) ||
                list.entryList==null) return null;
            var count:int=int(list.entryList.length),selection:int=int(list.selectedIndex);
            if(count<0 || count>100000 || (count>0 && (selection<0 || selection>=count ||
                list.entryList[selection]==null))) return null;
            // Empty categories are valid. No requirement that NEW contain an item.
            return {list:list,data:list.entryList,label:label,count:count,selection:selection,
                item:count>0?list.entryList[selection]:null};
        }
        private function restoreArrivalClip(q:Object):void {
            if(!q) return;
            var p:DisplayObject=q.clip as DisplayObject;
            if(p && Math.abs(p.alpha-Number(q.last))<.002) p.alpha=Number(q.base);
        }
        private function finishInventoryArrival():void {
            if(!arrival) return;
            restoreArrivalClip(arrival.body);restoreArrivalClip(arrival.header);
            arrival=null;
        }
        private function arrivalClip(p:DisplayObject):Object {
            if(!p || !p.stage || !p.visible || p.alpha<=0) return null;
            var q:Object={clip:p,base:p.alpha,last:p.alpha};
            p.alpha=q.base*.12;q.last=p.alpha;return q;
        }
        private function arrivalOpacity(q:Object,f:Number):void {
            if(!q) return;
            var p:DisplayObject=q.clip as DisplayObject;
            if(!p || !p.stage || Math.abs(p.alpha-Number(q.last))>=.002) return;
            p.alpha=Number(q.base)*f;q.last=p.alpha;
        }
        private function inventoryArrivalFrame():Boolean {
            if(!pipboyTabsCompatibility || !slide || !slide.enabled) {finishInventoryArrival();return false;}
            var root:Object=menuRoot(),page:DisplayObjectContainer=currentPipboyPage();
            if(!root || !("DataObj" in root) || !root.DataObj || !("CurrentPage" in root)) {
                finishInventoryArrival();arrivalRoot=null;arrivalMain=-1;arrivalPage=null;return false;
            }
            var main:int=int(root.DataObj.CurrentPage);
            if(main!=1) {
                finishInventoryArrival();arrivalRoot=root;arrivalMain=main;arrivalPage=page;
                if(arrivalIntent && (arrivalIntent.root!==root || getTimer()-arrivalIntent.at>700)) arrivalIntent=null;
                return false;
            }
            if(!page) return arrival!=null;
            var entered:Boolean=root!==arrivalRoot || arrivalMain!=1 || page!==arrivalPage;
            arrivalRoot=root;arrivalMain=main;arrivalPage=page;
            var now:int=getTimer();
            if(entered) {
                // A replacement page may arrive inside the same initial load.
                // Carry its original deadline rather than extending it repeatedly.
                var started:int=arrival?int(arrival.start):now;
                if(arrivalIntent && arrivalIntent.root===root && now-arrivalIntent.at<=700) started=int(arrivalIntent.at);
                arrivalIntent=null;
                finishInventoryArrival();
                if(statRoute || confirmationState() || now-started>=500) return false;
                // Preserve an explicitly requested incoming INV slide. Other arrivals
                // invalidate the animator just as before.
                if(!slide.pendingMainTo(root,1)) slide.reset();
                var strip:DisplayObject=childNamed(root.Header_mc,"TabHeader_mc");
                arrival={body:arrivalClip(page),header:arrivalClip(strip),start:started,stable:now,sig:"",reveal:-1,readyState:null,readySince:now,frames:0};
            }
            if(!arrival) return false;
            if(confirmationState()) {finishInventoryArrival();return false;}
            var tf:TextField=slotField(root,0);
            var sig:String=int(root.DataObj.CurrentTab)+":"+(tf?labelKey(tf.text):"");
            // Observe all five live header slots, not just the native index.
            for(var i:int=-2;i<=2;++i) {
                var f:TextField=slotField(root,i);
                sig+="|"+(f?labelKey(f.text):"");
            }
            var listState:Object=arrivalListState(root,page);
            var oldState:Object=arrival.readyState;
            if(!listState || !oldState || listState.list!==oldState.list ||
                listState.data!==oldState.data || listState.label!=oldState.label ||
                listState.count!=oldState.count || listState.selection!=oldState.selection ||
                listState.item!==oldState.item) {
                arrival.readyState=listState;arrival.readySince=now;arrival.frames=listState?1:0;
            } else ++arrival.frames;
            if(sig!=arrival.sig) {
                arrival.sig=sig;arrival.stable=now;
                if(arrival.reveal>=0 && now-arrival.start<500) {
                    arrival.reveal=-1;arrivalOpacity(arrival.body,.12);arrivalOpacity(arrival.header,.12);
                }
            }
            var ready:Boolean=listState!=null && arrival.frames>=2 &&
                now-arrival.readySince>=65 && now-arrival.stable>=65 &&
                // Virtual NEW may settle earlier than the vanilla fallback.
                (listState.label=="NEW" || now-arrival.start>=150);
            if(arrival.reveal<0 && (ready || now-arrival.start>=500)) {
                arrival.reveal=now;log("NEW arrival: "+(ready?"list ready ":"bounded fallback ")+sig);
            }
            if(arrival.reveal>=0) {
                var t:Number=Math.min(1,(now-arrival.reveal)/75);
                var opacity:Number=.12+.88*t*t*(3-2*t);
                arrivalOpacity(arrival.body,opacity);arrivalOpacity(arrival.header,opacity);
                if(t>=1) {finishInventoryArrival();return false;}
            }
            return true;
        }

        private var pendingNavLabel:String="";
        private var pendingNavPage:int=-1,pendingNavTab:int=-1,pendingNavUntil:int=0;
        private var pendingNavMain:Boolean=false;
        private var pendingNavMoviePage:DisplayObjectContainer=null;
        private function clearNavigationLease():void {
            pendingNavRoot=null;pendingNavMoviePage=null;pendingNavLabel="";
        }
        private function navBusy(root:Object):Boolean {
            if(!root || pendingNavRoot!==root || getTimer()>=pendingNavUntil) {clearNavigationLease();return false;}
            var label:String=tabLabel(slotField(root,0));
            var page:DisplayObjectContainer=currentPipboyPage();
            if(pendingNavMain) {
                if(page && page!==pendingNavMoviePage && shown(page) && int(root.DataObj.CurrentPage)!=pendingNavPage) {
                    clearNavigationLease();return false;
                }
                return true;
            }
            if(int(root.DataObj.CurrentPage)!=pendingNavPage ||
                (pendingNavLabel.length ? label.length && label!=pendingNavLabel : int(root.DataObj.CurrentTab)!=pendingNavTab)) {
                clearNavigationLease();return false;
            }
            return true;
        }
        private function markNavigation(root:Object,main:Boolean):void {
            pendingNavRoot=root;pendingNavLabel=main?"":tabLabel(slotField(root,0));
            pendingNavMain=main;pendingNavMoviePage=currentPipboyPage();
            pendingNavPage=int(root.DataObj.CurrentPage);pendingNavTab=int(root.DataObj.CurrentTab);
            pendingNavUntil=getTimer()+700;
        }

        // PBT/NEW can change page and subtab ownership asynchronously. Keep
        // the reported INV/DATA boundary completely native until verified.
        private function nativeMainBoundary(root:Object,direction:int):Boolean {
            if(!pipboyTabsCompatibility || !root || !root.DataObj) return false;
            var from:int=int(root.DataObj.CurrentPage),to:int=from+direction;
            return (from==1 && to==2) || (from==2 && to==1);
        }
        private var pageTrace:Object=null;
        private function beginPageTrace(root:Object,direction:int):void {
            pageTrace={root:root,from:int(root.DataObj.CurrentPage),oldTab:int(root.DataObj.CurrentTab),
                to:int(root.DataObj.CurrentPage)+direction,oldLabel:tabLabel(slotField(root,0)),
                oldPage:currentPipboyPage(),deadline:getTimer()+950,last:""};
            log("navigation: page request "+pageTrace.from+"/"+pageTrace.oldTab+
                " ["+pageTrace.oldLabel+"] -> "+pageTrace.to);
        }
        private function observePageTrace():void {
            if(!pageTrace) return;
            try {
                var q:Object=pageTrace,root:Object=menuRoot(),page:Object=currentPipboyPage();
                if(root!==q.root || !root || !root.DataObj) {pageTrace=null;return;}
                var main:int=int(root.DataObj.CurrentPage),sub:int=int(root.DataObj.CurrentTab);
                var selected:String=tabLabel(slotField(root,0));
                var names:Array=[];
                if(page && "TabNames" in page && page.TabNames)
                    for(var i:int=0;i<Math.min(32,page.TabNames.length);++i) names.push(String(page.TabNames[i]));
                var state:String=main+"/"+sub+" ["+selected+"] page="+(page?getQualifiedClassName(page):"pending")+
                    " newPage="+(page!==q.oldPage)+" tabs="+names.join("|");
                if(state!=q.last) {q.last=state;log("navigation: page state "+state);}
                if(getTimer()>=q.deadline) {log("navigation: page settled "+state);pageTrace=null;}
            } catch(ignore:Error) {pageTrace=null;}
        }

        private function changeTab(direction:int,main:Boolean):Boolean
        {
            if(!navAllowed() || Math.abs(direction)!=1) return false;
            var root:Object=menuRoot(),page:Object=currentPipboyPage();
            if(statRoute || navBusy(root)) {if(slide) slide.releaseBack();return false;}
            var route:Object=main?null:subRoute(root,page,direction);
            var nativeBoundary:Boolean=main && nativeMainBoundary(root,direction);
            if(main && (int(root.DataObj.CurrentPage)+direction<0 ||
                int(root.DataObj.CurrentPage)+direction>=5)) {
                if(slide) slide.releaseBack();return false;
            }
            if(route && !route.allowed) {
                if(slide) slide.releaseBack();
                log("navigation: rejected blank adjacent header slot");
                return false;
            }
            if(pipboyTabsCompatibility) {
                // Animate only a positively mapped native subtab. Custom/virtual
                // routes use the game's own visuals and never move a shared page.
                if(slide) {
                    if(!nativeBoundary && (main || (route && route.exact)))
                        slide.prepare(root,page as DisplayObject,direction,main,route?route.to:"",route && route.exact?int(route.index):-1);
                    else if(nativeBoundary) slide.reset();
                    else slide.cancel();
                }
                if(nativeBoundary) log("navigation: INV/DATA native-only boundary");
                if(main && verbose) beginPageTrace(root,direction);
                if(main && int(root.DataObj.CurrentPage)+direction==1) expectInventory(root);
                markNavigation(root,main);
                // A verified live tab event is preferable to a queued pulse:
                // no stale index arithmetic or extra press/release at a mod edge.
                if(route && route.exact && dispatchHeaderTab(root.Header_mc,route.index)) {
                    if(slide) slide.accepted(true);
                    return true;
                }
                var glyph:String=main?(direction>0?"N":"I"):(direction>0?"U":"T");
                if(helper && "PressPrompt" in helper && helper.PressPrompt(glyph,true)) {
                    if(slide) slide.accepted(true);
                    log("navigation: mod-owned "+(main?"page":"subtab")+" "+direction+(route&&route.to?" -> "+route.to:""));
                    return true;
                }
                clearNavigationLease();pageTrace=null;
                if(slide) slide.accepted(false);
                return false;
            }
            var next:int=int(main?root.DataObj.CurrentPage:root.DataObj.CurrentTab)+direction;
            if(next<0 || (main && next>=5) || (!main &&
                (!("TabNames" in page) || !page.TabNames || next>=page.TabNames.length ||
                !labelKey(page.TabNames[next]).length ||
                (page.CanSwitchTabs is Function && !page.CanSwitchTabs(next))))) {
                if(slide) slide.releaseBack();return false;
            }
            if(slide) slide.prepare(root,page as DisplayObject,direction,main,route&&route.known?route.to:"",main?-1:next);
            markNavigation(root,main);
            if(main) root.TryToSetPage(next);else root.TryToSetTab(next);
            if(slide) slide.accepted(true);
            return true;
        }

		// A separately injected NEW tab may not be in the vanilla five text slots.
		// Prefer its real click target; otherwise use an exact live TabNames match.
		private function newTabHit(c:DisplayObjectContainer,p:Point,depth:int=0):Object
		{
			if(!c || depth>MAX_DEPTH || !c.visible || c.alpha<=0 || c==this) return null;
			for(var i:int=c.numChildren-1;i>=0;--i) {
				var d:DisplayObject=c.getChildAt(i);
				if(!d || !d.visible || d.alpha<=0) continue;
				var o:Object=d;
				if("entryList" in o && "selectedIndex" in o) continue;
				if(d is TextField && visibleHit(d,p)) {
					var label:String=TextField(d).text.replace(/^\s+|\s+$/g,"").toUpperCase();
					if(label=="NEW" || label=="$NEW") {
						var root:Object=menuRoot(),page:Object=currentPipboyPage();
						var index:int=tabIndexForLabel(page,"NEW");
						// Only consider actual click listeners on the label or a nearby
						// containing control; don't treat arbitrary NEW item text as a tab.
						var n:DisplayObject=d;
						for(var k:int=0;n && n!==c.parent && k<3;++k,n=n.parent) {
							var candidate:Object=n;
							if("enabled" in candidate && !candidate.enabled) continue;
							if(n.hasEventListener(MouseEvent.CLICK)) return {label:d,obj:n,event:MouseEvent.CLICK,index:index};
							if(n.hasEventListener(MouseEvent.MOUSE_UP)) return {label:d,obj:n,event:MouseEvent.MOUSE_UP,index:index};
						}
						// A text label without a real control is not a custom hit target.
					}
				}
				if(d is DisplayObjectContainer) {
					var hit:Object=newTabHit(d as DisplayObjectContainer,p,depth+1);
					if(hit) return hit;
				}
			}
			return null;
		}
		private function customPipTab(p:Point):Object
		{
			if(!navAllowed()) return null;
			var root:Object=menuRoot(),hdr:Object=root.Header_mc;
			var strip:DisplayObjectContainer=childNamed(hdr,"TabHeader_mc") as DisplayObjectContainer;
			return strip?customTab(strip,p,0):null;
		}
		private function newTabAt(p:Point):Object
		{
			var root:Object=menuRoot();
			if(!root || !("DataObj" in root) || !root.DataObj || int(root.DataObj.CurrentPage)!=1 || !navAllowed()) return null;
            // Never search inventory content, item names, notifications or STAT.
            // An injected control must actually live in the tab header.
            var strip:DisplayObjectContainer=childNamed(root.Header_mc,"TabHeader_mc") as DisplayObjectContainer;
            return newTabHit(strip,p);
		}
		private function activateNew(hit:Object,p:Point):void
		{
			var root:Object=menuRoot(),page:Object=currentPipboyPage();
			if(!navAllowed() || !hit || statRoute || int(root.DataObj.CurrentPage)!=1 || navBusy(root)) return;
            markNavigation(root,false);
			if(hit.index>=0 && page && page.CanSwitchTabs is Function && page.CanSwitchTabs(hit.index)) {
				if(!pipboyTabsCompatibility) {root.TryToSetTab(hit.index);log("NEW: live tab index "+hit.index);return;}
				if(dispatchHeaderTab(root.Header_mc,hit.index)) return;
			}
			var obj:DisplayObject=hit.obj as DisplayObject;
			if(obj && obj.stage) {
				var local:Point=obj.globalToLocal(p);
				obj.dispatchEvent(new MouseEvent(hit.event,true,true,local.x,local.y));
				log("NEW: native control "+obj.name+" "+hit.event);
			}
		}

        // STAT shortcuts are limited to the actual visible status panel.
        // Use the native game's named controls (not screen coordinates).
        private function statShortcut(p:Point):Object {
            if(!navAllowed() || confirmationState()) return null;
            var root:Object=menuRoot(),page:Object=currentPipboyPage();
            if(int(root.DataObj.CurrentPage)!=0 || !page) return null;
            var status:DisplayObject=childNamed(page,"StatusTab_mc");
            if(!shown(status)) return null;
            var panel:Object=status;
            var targets:Array=[
                {kind:"perks",obj:childNamed(panel,"ConditionBoy_mc")},
                {kind:"weapons",obj:childNamed(childNamed(panel,"DMGWidget_mc"),"Icon_mc")},
                {kind:"apparel",obj:childNamed(childNamed(panel,"DRWidget_mc"),"Icon_mc")}
            ];
            // Small icon targets take precedence over a larger avatar bound.
            for(var i:int=targets.length-1;i>=0;--i) {
                var hit:Object=targets[i];
                if(visibleHit(hit.obj as DisplayObject,p)) {
                    hit.root=root;hit.page=page;hit.tab=int(root.DataObj.CurrentTab);
                    return hit;
                }
            }
            return null;
        }
        private function inventoryCategory(value:*):String {
            var key:String=labelKey(value);
            if(key=="INVENTORYCATEGORYWEAPONS" || key=="WEAPONS") return "weapons";
            if(key=="INVENTORYCATEGORYAPPAREL" || key=="APPAREL" ||
                key=="INVENTORYCATEGORYARMOR" || key=="ARMOR") return "apparel";
            return "";
        }
        private function inventoryCategoryIndex(page:Object,kind:String):int {
            if(!page || !("TabNames" in page) || !page.TabNames || page.TabNames.length>256) return -1;
            var found:int=-1;
            for(var i:int=0;i<page.TabNames.length;++i) {
                if(inventoryCategory(page.TabNames[i])!=kind) continue;
                if(found>=0) return -1;
                found=i;
            }
            return found;
        }
        private function activateStat(hit:Object):void {
            var root:Object=hit.root;
            if(!navAllowed() || statRoute || navBusy(root)) return;
            if(slide) slide.reset();
            if(hit.kind=="perks") {
                // Root ProcessUserEvent handles YButton release via ShowPerksMenu.
                if(root.ProcessUserEvent is Function) {
                    root.ProcessUserEvent("YButton",false);
                    log("STAT: avatar -> native perk chart");
                }
                return;
            }
            // First switch the page through its native header event. Do not
            // set a tab while the old STAT movie is still current.
            statRoute={root:root,from:hit.page,kind:hit.kind,deadline:getTimer()+1500,
                observed:null,index:-1,at:0,sent:false};
            markNavigation(root,true);
            if(!dispatchHeaderTab(root.Header_mc,1,true)) root.TryToSetPage(1);
            log("STAT: request INV -> "+hit.kind);
        }
        private function advanceStatRoute():void {
            if(!statRoute) return;
            try {
                var q:Object=statRoute,root:Object=menuRoot(),page:Object=currentPipboyPage();
                var now:int=getTimer();
                if(root!==q.root || !root || !root.DataObj || confirmationState() || activeQuantity() ||
                    now>=q.deadline) {
                    log("STAT: shortcut ended without confirmed destination");
                    statRoute=null;clearNavigationLease();return;
                }
                var main:int=int(root.DataObj.CurrentPage);
                if(main!=0 && main!=1) {statRoute=null;clearNavigationLease();return;}
                if(main!=1 || !page || page===q.from || !shown(page as DisplayObject)) return;
                var index:int=inventoryCategoryIndex(page,q.kind);
                if(index<0 || !(page.CanSwitchTabs is Function) || !page.CanSwitchTabs(index)) return;
                var selected:String=tabLabel(slotField(root,0));
                // Native index alone is insufficient: virtual NEW can share it.
                if(int(root.DataObj.CurrentTab)==index && inventoryCategory(selected)==q.kind) {
                    log("STAT: confirmed "+q.kind+" index="+index);
                    statRoute=null;clearNavigationLease();return;
                }
                if(q.sent) return; // one request, never chase a mod with repeated input
                if(q.observed!==page || q.index!=index || q.label!=selected) {
                    q.observed=page;q.index=index;q.label=selected;q.at=now;return;
                }
                if(!selected.length || now-int(q.at)<30 || !navAllowed()) return;
                q.sent=true;
                // Give NEW/PBT the same native tab event as a real header click.
                // Do not send an edge sentinel or a D-pad pulse for a shortcut.
                // Virtual NEW may share the native WEAPONS index. Use its verified
                // right-neighbor controller route rather than a same-index event.
                if(selected=="NEW" && int(root.DataObj.CurrentTab)==index) {
                    if(inventoryCategory(tabLabel(slotField(root,1)))==q.kind && helper)
                        helper.PressPrompt("U",true);
                } else if(!dispatchHeaderTab(root.Header_mc,index)) root.TryToSetTab(index);
                log("STAT: requested exact "+q.kind+" index="+index+" from "+selected);
            } catch(ignore:Error) {statRoute=null;clearNavigationLease();}
        }

		private function bookRoot():Object
		{
			var root:Object=menuRoot();
			return root && "TurnPage" in root && root.TurnPage is Function &&
				"ReferenceTextInstance" in root?root:null;
		}
		// Book.swf draws text over a 3D paper model. Use only visible live
		// RefText page fields, not the hidden pagination reference field.
		private function bookBounds(root:Object):Rectangle
		{
			var c:DisplayObjectContainer=root as DisplayObjectContainer;
			if(!c) return null;
			var r:Rectangle=null;
			for(var i:int=0;i<c.numChildren;++i) {
				var d:DisplayObject=c.getChildAt(i),o:Object=d;
				if(!d || !d.visible || d.alpha<=0 || !("pageNum" in o)) continue;
				var tf:DisplayObject=childNamed(o,"PageTextField");
				if(!tf || !tf.visible || tf.alpha<=0) continue;
				var bounds:Rectangle=tf.getBounds(stage);
				if(bounds.width>4 && bounds.height>4) r=r?r.union(bounds):bounds;
			}
			if(r) r.inflate(Math.max(36,r.width*.15),Math.max(54,r.height*.25));
			return r;
		}
		private function bookSwipe(direction:int):void
		{
			// The engine owns pagination and any page-turn animation.
			// BookMenu's AS button callbacks are trace-only stubs.
			if(bookRoot() && helper && helper.PressPrompt(direction>0?"N":"I")) log("book: page swipe "+direction);
		}

		private function drawProbe(p:Point):void
		{
			if(!showTouchProbe) return;
			if(!probe) {probe=new Sprite();probe.mouseEnabled=false;probe.mouseChildren=false;addChild(probe);}
			probe.graphics.clear();
			probe.graphics.lineStyle(2,0xFF00FF,1);
			probe.graphics.drawCircle(0,0,10);
			probe.graphics.moveTo(-16,0);probe.graphics.lineTo(16,0);
			probe.graphics.moveTo(0,-16);probe.graphics.lineTo(0,16);
			var q:Point=globalToLocal(p);probe.x=q.x;probe.y=q.y;probe.visible=true;probeUntil=getTimer()+1800;
		}

		// Detect the actual focused dialog. The SWF root is often a wrapper,
		// not ContainerMenu itself (including FallUI/custom interfaces).
		private function isQuantity(o:Object):Boolean
		{
			if(!o || !(o is DisplayObject)) return false;
			var d:DisplayObject=o as DisplayObject;
			for(var p:DisplayObject=d;p;p=p.parent) if(!p.visible || p.alpha<=0) return false;
			if("opened" in o && "QuantityScrollbar_mc" in o) return Boolean(o.opened);
			return "Slider_mc" in o && "count" in o && getQualifiedClassName(o).indexOf("QuantityMenuNEW")>=0;
		}

		private function findQuantity(c:DisplayObjectContainer,depth:int=0):Object
		{
			if(!c || depth>MAX_DEPTH || !c.visible || c.alpha<=0 || c==this || c==parent) return null;
			if(isQuantity(c) && ("opened" in c || (stage.focus && c.contains(stage.focus)))) return c;
			var o:Object=c;
			if("QuantityMenu_mc" in o && isQuantity(o.QuantityMenu_mc) && "opened" in o.QuantityMenu_mc) return o.QuantityMenu_mc;
			for(var i:int=c.numChildren-1;i>=0;--i) {
				var q:Object=findQuantity(c.getChildAt(i) as DisplayObjectContainer,depth+1);
				if(q) return q;
			}
			return null;
		}

		private function activeQuantity():Object
		{
			for(var node:DisplayObject=stage?stage.focus:null;node;node=node.parent) {
				if(isQuantity(node)) return node;
			}
			var root:Object=menuRoot(),page:Object=currentPipboyPage();
			for each(var owner:Object in [root,page]) {
				if(owner && "QuantityMenu_mc" in owner && isQuantity(owner.QuantityMenu_mc) && "opened" in owner.QuantityMenu_mc)
					return owner.QuantityMenu_mc;
			}
			return findQuantity(host as DisplayObjectContainer);
		}

		private function quantityOwner(q:Object):Object
		{
			for(var p:DisplayObject=DisplayObject(q).parent;p;p=p.parent) {
				var obj:Object=p;
				if("onQuantityAccepted" in obj && "onQuantityCanceled" in obj &&
					obj.onQuantityAccepted is Function && obj.onQuantityCanceled is Function) return obj;
			}
			return null;
		}

		private function childNamed(o:Object,name:String):DisplayObject
		{
			if(!o) return null;
			if(name in o && o[name] is DisplayObject) return o[name] as DisplayObject;
			return o is DisplayObjectContainer?DisplayObjectContainer(o).getChildByName(name):null;
		}

		private function sliderParts(q:Object):Object
		{
			if(!q) return null;
			var modern:Boolean="Slider_mc" in q && "count" in q;
			var bar:Object=modern?q.Slider_mc:("QuantityScrollbar_mc" in q?q.QuantityScrollbar_mc:null);
			if(!bar) return null;
			var track:DisplayObject=childNamed(bar,modern?"SliderBackground_mc":"Track_mc");
			if(!track) track=childNamed(bar,modern?"Track_mc":"BarCatcher_mc");
			var low:String=modern?"minValue":"MinValue",high:String=modern?"maxValue":"MaxValue";
			if(!track || !(low in bar) || !(high in bar) || !("value" in bar)) return null;
			var min:Number=Number(bar[low]),max:Number=Number(bar[high]);
			if(!isFinite(min)||!isFinite(max)||max<1||max<min) return null;
			return {bar:bar,track:track,min:min,max:max,modern:modern};
		}

		private function sliderHit(parts:Object,p:Point):Boolean
		{
			if(!parts) return false;
			var r:Rectangle=DisplayObject(parts.track).getBounds(stage);
			// The thumb can extend beyond the thin painted line. Give it a
			// touch-sized vertical target without swallowing the preview.
			r.inflate(10,18);
			return r.contains(p.x,p.y);
		}

		private function quantityAt(q:Object,p:Point,allowOutside:Boolean=false):Boolean
		{
			if(!isQuantity(q)) return false;
			var parts:Object=sliderParts(q);
			if(!parts || (!allowOutside && !sliderHit(parts,p))) return false;
			if(allowOutside && activeQuantity()!=q) return false;
			var track:DisplayObject=parts.track as DisplayObject;
			var bounds:Rectangle=track.getBounds(track),pt:Point=track.globalToLocal(p);
			if(bounds.width<=0) return false;
			var fraction:Number=Math.max(0,Math.min(1,(pt.x-bounds.left)/bounds.width));
			var next:int=Math.max(1,Math.min(int(parts.max),Math.round(parts.min+fraction*(parts.max-parts.min))));
			if(next!=int(parts.bar.value)) {
				parts.bar.value=next;
				if(!parts.modern) {
					parts.bar.dispatchEvent(new Event("Option_Scrollbar::VALUE_CHANGE",true,true));
					try {
						var domain:Object=DisplayObject(q).loaderInfo.applicationDomain;
						if(domain.hasDefinition("Shared.CustomEvent")) {
							var ce:Class=domain.getDefinition("Shared.CustomEvent") as Class;
							q.dispatchEvent(new ce("QuantityChanged",next,true));
						}
					} catch(ignore:Error) {}
				}
				log("quantity: "+next+" / "+parts.max);
			}
			return true;
		}

		// Barter/storage have two list columns with a native item preview
		// between them. Use their actual stage bounds, not fixed 1280x800
		// coordinates. The slider and any quantity text take precedence.
		private function previewRegion(q:Object,owner:Object=null):Rectangle
		{
			if(q) owner=quantityOwner(q);
			if(!owner || !("PlayerInventory_mc" in owner) || !("ContainerList_mc" in owner)) return null;
			var left:DisplayObject=childNamed(owner.PlayerInventory_mc,"PlayerList_mc");
			var right:DisplayObject=owner.ContainerList_mc as DisplayObject;
			if(!left || !right) return null;
			var l:Rectangle=left.getBounds(stage),r:Rectangle=right.getBounds(stage);
			if(l.x>r.x) {var temp:Rectangle=l;l=r;r=temp;}
			var parts:Object=sliderParts(q);
			var top:Number=Math.max(0,Math.min(l.top,r.top));
			var bottom:Number=Math.min(stage.stageHeight,Math.max(l.bottom,r.bottom));
			if(parts) bottom=Math.min(bottom,DisplayObject(parts.track).getBounds(stage).top-22);
			else if(q) bottom=Math.min(bottom,DisplayObject(q).getBounds(stage).top-8);
			else {
				var card:DisplayObject=childNamed(owner,"ItemCard_mc");
				if(card && card.visible && card.alpha>0) {
					var cb:Rectangle=card.getBounds(stage);
					if(cb.right>l.right && cb.left<r.left && cb.top>top) bottom=Math.min(bottom,cb.top-4);
				}
			}
			var gap:Rectangle=new Rectangle(l.right+4,top,r.left-l.right-8,bottom-top);
			return gap.width>=40 && gap.height>=40?gap:null;
		}

		// Identify Bethesda's actual trade-price widget, including a nested
		// BarterMenu behind a modded SWF wrapper. Never use a guessed preview area.
		private function tradeOwner(c:DisplayObjectContainer,depth:int=0):Object
		{
			if(!c || depth>MAX_DEPTH || !c.visible || c.alpha<=0 || c==this) return null;
			var o:Object=c;
			if("PlayerInventory_mc" in o && "ContainerInventory_mc" in o && "ContainerList_mc" in o &&
				"CapsTransferInfo_mc" in o && "onAcceptTrade" in o && o.onAcceptTrade is Function &&
				("isValidTrade" in o || "bIsValidTrade" in o)) return o;
			for(var i:int=0;i<c.numChildren;++i) {
				var child:DisplayObjectContainer=c.getChildAt(i) as DisplayObjectContainer;
				if(child) {
					var match:Object=tradeOwner(child,depth+1);
					if(match) return match;
				}
			}
			return null;
		}
		private function tradeCounterHit(p:Point):Object
		{
			var root:Object=menuRoot();
			var owner:Object=tradeOwner(root as DisplayObjectContainer);
			if(!owner) return null;
			var box:DisplayObject=childNamed(owner,"CapsTransferInfo_mc");
			if(!box || !box.stage) return null;
			for(var n:DisplayObject=box;n;n=n.parent) if(!n.visible || n.alpha<=0) return null;
			var r:Rectangle=null;
			for each(var name:String in ["TransferCaps_tf","TransferCapsIcon_mc","TotalCost_tf"]) {
				var d:DisplayObject=childNamed(box,name);
				if(!d || !d.visible || d.alpha<=0) continue;
				var bounds:Rectangle=d.getBounds(stage);
				if(bounds.width<=0 || bounds.height<=0) continue;
				r=r?r.union(bounds):bounds;
			}
			if(!r) return null;
			r.inflate(8,6);
			return r.contains(p.x,p.y)?{owner:owner,box:box,bounds:r}:null;
		}
		private function tradeHit(p:Point):Object
		{
			var counter:Object=tradeCounterHit(p);
			if(counter && validTrade(counter.owner)) {counter.kind="counter";return counter;}
			var owner:Object=tradeOwner(menuRoot() as DisplayObjectContainer);
			if(!owner || activeQuantity() || !validTrade(owner)) return null;
			var r:Rectangle=previewRegion(null,owner);
			// A quantity dialog previously reported the same center gap.
			// Do not use a hardcoded screen fraction or claim a list/card.
			if(!r || !r.contains(p.x,p.y)) return null;
			var card:DisplayObject=childNamed(owner,"ItemCard_mc");
			if(visibleHit(card,p)) return null;
			return {owner:owner,box:owner,kind:"preview",bounds:r};
		}

		private function validTrade(owner:Object):Boolean
		{
			if(!owner || ("MessageBoxIsActive" in owner && owner.MessageBoxIsActive)) return false;
			return "isValidTrade" in owner?Boolean(owner.isValidTrade):Boolean(owner.bIsValidTrade);
		}

		// Bethesda ContainerMenu/BarterMenu header arrows use a dedicated
		// HeaderArrow::mouse_up event. Transparent hitboxes use MouseEvent.MOUSE_UP.
		// Dispatch to the identified object, not the stage's stale mouse position.
		private function categoryLabel(s:String):String
		{
			return s.toUpperCase().replace(/[^A-Z0-9]/g,"").replace(/^INVENTORYCATEGORY/,"").replace(/MINE$/,"");
		}

		// Look for actual clickable sibling controls in the live header band.
		// Never enter inventory entries, and never infer a fixed category count.
		private function collectBarterTabs(c:DisplayObjectContainer,band:Rectangle,out:Array,depth:int=0):void
		{
			if(!c || depth>9 || out.length>=64 || !c.visible || c.alpha<=0 || c==this || c==parent) return;
			var n:int=Math.min(c.numChildren,128);
			for(var i:int=0;i<n;++i) {
				var d:DisplayObject=c.getChildAt(i),o:Object=d;
				if(!d || !d.visible || d.alpha<=0 || d==this || d==parent) continue;
				if("entryList" in o && "selectedIndex" in o) continue;
				var b:Rectangle=d.getBounds(stage);
				if(!band.intersects(b)) continue;
				var tag:String=(d.name+" "+getQualifiedClassName(d)).toLowerCase();
				var tf:TextField=d as TextField;
				var label:String=tf?categoryLabel(tf.text):"";
				if(!label) {
					for each(var name:String in ["textField","textField_tf","Label_tf","label_tf","Text_tf","Name_tf"]) {
						var f:TextField=childNamed(o,name) as TextField;
						if(f && f.visible && f.text) {label=categoryLabel(f.text);break;}
					}
				}
				if(!label && "label" in o && o.label is String) label=categoryLabel(String(o.label));
				var looksLikeTab:Boolean=/tab|category|filter/.test(tag) || /^(ALL|INVENTORY|WEAPONS?|APPAREL|ARMOR|AID|FOOD|DRINK|CHEMS?|MISC|JUNK|MODS?|AMMO|HOLO(TAPES?)?|NOTES?|BOOKS?|FAVORITES?|FAV|KEYS?|MATERIALS?|MEDS?)$/.test(label);
				var event:String=d.hasEventListener(MouseEvent.CLICK)?MouseEvent.CLICK:d.hasEventListener(MouseEvent.MOUSE_UP)?MouseEvent.MOUSE_UP:"";
				// Text labels sometimes have their listener on the immediate parent.
				var control:DisplayObject=d;
				if(!event && tf && looksLikeTab && d.parent && d.parent!=c.parent) {
					if(d.parent.hasEventListener(MouseEvent.CLICK)) {control=d.parent;event=MouseEvent.CLICK;}
					else if(d.parent.hasEventListener(MouseEvent.MOUSE_UP)) {control=d.parent;event=MouseEvent.MOUSE_UP;}
				}
				var selected:Boolean=("selected" in o && o.selected===true) ||
					("isSelected" in o && o.isSelected===true) || ("bSelected" in o && o.bSelected===true);
				var co:Object=control;
				selected=selected || ("selected" in co && co.selected===true) ||
					("isSelected" in co && co.isSelected===true) || ("bSelected" in co && co.bSelected===true);
				if(looksLikeTab && (event || selected) && !/arrow|hitbox|switchbutton|tabbar|tabholder|filterholder|categoryholder/.test(tag) &&
					b.width>=4 && b.height>=4 && b.width<=band.width*.8 && b.height<=band.height &&
					band.contains(b.x+b.width*.5,b.y+b.height*.5)) {
					var duplicate:Boolean=false;
					for each(var old:Object in out) if(old.obj==control) {duplicate=true;break;}
					if(!duplicate) out.push({obj:control,event:event,bounds:b,label:label,selected:selected});
				}
				if(d is DisplayObjectContainer) collectBarterTabs(d as DisplayObjectContainer,band,out,depth+1);
			}
		}

		// Exact DEF_UI icon strips verified in the supplied BarterMenu and
		// ContainerMenu ABC: my_head/my_head_c, m_* children, MOUSE_UP.
		private function defInventoryOwner(c:DisplayObjectContainer,depth:int=0):Object
		{
			if(!c || depth>6 || !c.visible || c.alpha<=0 || c==this) return null;
			var o:Object=c;
			if("PlayerInventory_mc" in o && "ContainerInventory_mc" in o &&
				"ContainerList_mc" in o && "my_tab" in o && "my_tab_c" in o) return o;
			for(var i:int=0;i<Math.min(c.numChildren,64);++i) {
				var child:DisplayObjectContainer=c.getChildAt(i) as DisplayObjectContainer;
				if(child) {var found:Object=defInventoryOwner(child,depth+1);if(found) return found;}
			}
			return null;
		}
		private function inventoryCategoryOwner():Object
		{
			var root:DisplayObjectContainer=menuRoot() as DisplayObjectContainer;
			var exact:Object=defInventoryOwner(root);
			return exact?exact:tradeOwner(root);
		}
		private function findNamedStrip(c:DisplayObjectContainer,name:String,depth:int=0):DisplayObjectContainer
		{
			if(!c || depth>4) return null;
			var direct:DisplayObjectContainer=c.getChildByName(name) as DisplayObjectContainer;
			if(direct) return direct;
			for(var i:int=0;i<Math.min(c.numChildren,48);++i) {
				var child:DisplayObjectContainer=c.getChildAt(i) as DisplayObjectContainer;
				if(child) {var result:DisplayObjectContainer=findNamedStrip(child,name,depth+1);if(result) return result;}
			}
			return null;
		}
		private function defStrip(owner:Object,side:Object):DisplayObjectContainer
		{
			var player:Boolean=side==owner.PlayerInventory_mc;
			var strip:DisplayObjectContainer=childNamed(side,player?"my_head":"my_head_c") as DisplayObjectContainer;
			if(!strip && side) strip=findNamedStrip(side as DisplayObjectContainer,player?"my_head":"my_head_c");
			if(!strip || !strip.stage || !strip.numChildren || strip.numChildren>128) return null;
			for(var n:DisplayObject=strip;n;n=n.parent) if(!n.visible || n.alpha<=0) return null;
			return strip;
		}
		private function defTabs(owner:Object,side:Object):Array
		{
			var strip:DisplayObjectContainer=defStrip(owner,side),out:Array=[];
			if(!strip || !("my_tab" in owner) || !("my_tab_c" in owner)) return out;
			var key:String=side==owner.PlayerInventory_mc?"my_tab":"my_tab_c";
			var selected:int=int(owner[key]);
			for(var i:int=0;i<strip.numChildren;++i) {
				var d:DisplayObject=strip.getChildAt(i),o:Object=d;
				if(!d.visible || d.alpha<=0 || d.name.indexOf("m_")!=0 || !d.hasEventListener(MouseEvent.MOUSE_UP)) continue;
				var r:Rectangle=d.getBounds(stage);
				if(r.width<1 || r.height<1) continue;
				out.push({obj:d,event:MouseEvent.MOUSE_UP,bounds:r,owner:owner,side:side,direct:true,
					defTab:true,selectionKey:key,slot:i,selected:i==selected,label:("__text" in o?String(o.__text):d.name)});
			}
			return out;
		}

		private function barterTabs(owner:Object,side:Object):Array
		{
			var exact:Array=defTabs(owner,side);
			if(exact.length) return exact;
			var player:Boolean=side==owner.PlayerInventory_mc;
			var list:DisplayObject=player?childNamed(side,"PlayerList_mc"):owner.ContainerList_mc as DisplayObject;
			var hdr:DisplayObject=childNamed(side,player?"PlayerListHeader":"ContainerListHeader");
			if(!list || !hdr || !list.stage || !hdr.stage) return [];
			var lr:Rectangle=list.getBounds(stage),hr:Rectangle=hdr.getBounds(stage);
			var band:Rectangle=new Rectangle(lr.left-18,Math.max(-20,Math.min(hr.top,lr.top)-82),
				lr.width+36,0);
			band.bottom=Math.max(hr.bottom+20,lr.top+6);
			var tabs:Array=[];
			collectBarterTabs(owner as DisplayObjectContainer,band,tabs);
			var h:Object=hdr,active:String="";if("headerText" in h) active=categoryLabel(String(h.headerText));
			for each(var tab:Object in tabs) {
				tab.owner=owner;tab.side=side;tab.direct=true;
				if(active && tab.label==active) tab.selected=true;
				if(!tab.event && !tab.selected) tab.disabled=true;
			}
			tabs.sort(function(a:Object,b:Object):Number{return a.bounds.x-b.bounds.x;});
			return tabs;
		}

		private function barterDirectStep(owner:Object,side:Object,direction:int,p:Point):Boolean
		{
			var tabs:Array=defTabs(owner,side),selectedIndex:int=-1;
			// With synchronized tabs, the SWF creates only the player strip.
			if(!tabs.length && side==owner.ContainerInventory_mc && !defStrip(owner,side)) {
				// Shared strip is valid only if the installed layout actually synchronizes tabs.
				log("inventory: no visible vendor strip; trying shared categories");tabs=defTabs(owner,owner.PlayerInventory_mc);
			}
			if(!tabs.length) tabs=barterTabs(owner,side);
			if(tabs.length<2) return false;
			for(var i:int=0;i<tabs.length;++i) if(tabs[i].selected) {
				if(selectedIndex>=0) return false;
				selectedIndex=i;
			}
			if(selectedIndex<0) {log("barter: custom strip selection unknown ("+tabs.length+" controls)");return false;}
			for(var step:int=1;step<tabs.length;++step) {
				var idx:int=(selectedIndex+direction*step+tabs.length)%tabs.length;
				var tab:Object=tabs[idx],obj:Object=tab.obj;
				if(!tab.event || tab.disabled || ("enabled" in obj && !obj.enabled)) continue;
				tab.soundDirection=direction;
				activateHeader(tab,new Point(tab.bounds.x+tab.bounds.width*.5,tab.bounds.y+tab.bounds.height*.5));
				log("barter: live strip "+tabs[selectedIndex].label+" -> "+tab.label);
				return true;
			}
			return false;
		}

		private function barterAction(owner:Object,side:Object,direction:int):Object
		{
			if(!owner || !side || activeQuantity() || ("MessageBoxIsActive" in owner && owner.MessageBoxIsActive)) return null;
			var hdr:DisplayObject=childNamed(side,side==owner.PlayerInventory_mc?"PlayerListHeader":"ContainerListHeader");
			var hit:DisplayObject=childNamed(side,direction<0?"LeftHitBox_tf":"RightHitBox_tf");
			if(hit && hit.stage && hit.visible && hit.parent==side && hit.hasEventListener(MouseEvent.MOUSE_UP))
				return {owner:owner,side:side,obj:hit,event:MouseEvent.MOUSE_UP,dir:direction};
			var arrow:DisplayObject=childNamed(hdr,direction<0?"LeftArrow":"RightArrow");
			if(arrow && arrow.stage && arrow.visible && hdr && hdr.visible && arrow.parent==hdr)
				return {owner:owner,side:side,obj:arrow,event:arrow.hasEventListener(MouseEvent.MOUSE_UP)?MouseEvent.MOUSE_UP:"HeaderArrow::mouse_up",dir:direction};
			return null;
		}

		private function barterHeader(owner:Object,p:Point):Object
		{
			if(!owner || activeQuantity() || ("MessageBoxIsActive" in owner && owner.MessageBoxIsActive)) return null;
			var best:Object=null,bestScore:Number=Number.POSITIVE_INFINITY;
			for each(var side:Object in [owner.PlayerInventory_mc,owner.ContainerInventory_mc]) {
				if(!side) continue;
				var isPlayer:Boolean=side==owner.PlayerInventory_mc;
				var hdr:DisplayObject=childNamed(side,isPlayer?"PlayerListHeader":"ContainerListHeader");
				var list:DisplayObject=isPlayer?childNamed(side,"PlayerList_mc"):owner.ContainerList_mc as DisplayObject;
				if(!list || !list.stage) continue;
				var lr:Rectangle=list.getBounds(stage);
				var tabs:Array=barterTabs(owner,side);
				for each(var tab:Object in tabs) {
					var tb:Rectangle=Rectangle(tab.bounds).clone();
					tb.inflate(tab.selected?1:8,tab.selected?3:36);
					if(lr.top>tab.bounds.top) tb.bottom=Math.min(tb.bottom,lr.top);
					if(!tb.contains(p.x,p.y)) continue;
					var ts:Number=(tab.bounds.contains(p.x,p.y)?0:1000)+(tab.selected?80:0)+Math.abs(p.x-(tab.bounds.x+tab.bounds.width*.5));
					if(ts<bestScore) {best=tab;bestScore=ts;}
				}
				if(tabs.length>=2 || !hdr || !hdr.stage || !hdr.visible) continue;
				var hr:Rectangle=hdr.getBounds(stage);
				for each(var dir:int in [-1,1]) {
					var action:Object=barterAction(owner,side,dir);
					if(!action) continue;
					var arrow:DisplayObject=childNamed(hdr,dir<0?"LeftArrow":"RightArrow");
					var r:Rectangle=arrow && arrow.stage?arrow.getBounds(stage):DisplayObject(action.obj).getBounds(stage);
					if(r.width<=0 || r.height<=0) continue;
					var raw:Rectangle=r.clone();
					r.inflate(24,36);
					// Also permit the corresponding half of the category label.
					var mid:Number=hr.x+hr.width*.5;
					var lane:Rectangle=dir<0?new Rectangle(hr.left-18,hr.top-36,mid-hr.left+18,hr.height+72):
						new Rectangle(mid,hr.top-36,hr.right-mid+18,hr.height+72);
					r=r.union(lane);
					if(lr.top>hr.top) r.bottom=Math.min(r.bottom,lr.top);
					if(!r.contains(p.x,p.y)) continue;
					var score:Number=(raw.contains(p.x,p.y)?0:1000)+Math.abs(p.x-(raw.x+raw.width*.5));
					if(score<bestScore) {best=action;bestScore=score;}
				}
			}
			return best;
		}

		private function focusInventory(hit:Object):Boolean
		{
            if(!hit || !hit.list || !hit.list.stage || !shown(hit.owner as DisplayObject) || activeQuantity() ||
                inventoryCategoryOwner()!==hit.owner || ("MessageBoxIsActive" in hit.owner && hit.owner.MessageBoxIsActive)) return false;
            var actual:DisplayObject=hit.side===hit.owner.PlayerInventory_mc?
                childNamed(hit.side,"PlayerList_mc"):hit.side===hit.owner.ContainerInventory_mc?
                hit.owner.ContainerList_mc as DisplayObject:null;
            if(actual!==hit.list) return false;
			if(stage.focus===hit.list && !hit.list.disableInput && !hit.list.disableSelection) return true;
			var vendor:Boolean=hit.side===hit.owner.ContainerInventory_mc;
			if(vendor && hit.owner.SwitchToContainerList is Function) hit.owner.SwitchToContainerList(false);
			else if(!vendor && hit.owner.SwitchToPlayerList is Function) hit.owner.SwitchToPlayerList(false);
			else if(hit.owner.ProcessUserEvent is Function) hit.owner.ProcessUserEvent(vendor?"RTrigger":"LTrigger",false);
			var ok:Boolean=stage.focus===hit.list && !hit.list.disableInput && !hit.list.disableSelection;
			log("inventory: "+(vendor?"vendor":"player")+" focus="+ok+" disabled="+hit.list.disableInput+" selection="+hit.list.disableSelection);
			return ok;
		}
		private function barterInventory(p:Point):Object
		{
			var owner:Object=inventoryCategoryOwner();
			if(!owner || activeQuantity() || ("MessageBoxIsActive" in owner && owner.MessageBoxIsActive)) return null;
			for each(var side:Object in [owner.PlayerInventory_mc,owner.ContainerInventory_mc]) {
				var list:DisplayObject=side==owner.PlayerInventory_mc?childNamed(side,"PlayerList_mc"):owner.ContainerList_mc as DisplayObject;
				if(visibleHit(list,p)) return {owner:owner,side:side,list:list};
				// DEF_UI can dim/disable the inactive list, but its panel still
				// has a real viewport. Do not use a fixed screen half.
                if(list && list.stage && list.visible && shown(list.parent)) {
                    var r:Rectangle=list.getBounds(stage);
					if(r.width>0 && r.height>0 && r.contains(p.x,p.y)) return {owner:owner,side:side,list:list};
				}
			}
			return null;
		}

		private function barterStep(direction:int,p:Point):Boolean
		{
			if(!barterSwipe || inventoryCategoryOwner()!=barterSwipe.owner || activeQuantity() || ("MessageBoxIsActive" in barterSwipe.owner && barterSwipe.owner.MessageBoxIsActive)) return false;
			focusInventory(barterSwipe); // empty category may not permit focus
			if(barterDirectStep(barterSwipe.owner,barterSwipe.side,direction,p)) return true;
			var action:Object=barterAction(barterSwipe.owner,barterSwipe.side,direction);
			if(!action) return false;
			activateHeader(action,p);
			log("barter: inventory category swipe "+direction);
			return true;
		}

		private function hitHeader(root:Object,p:Point):Object
		{
			var barter:Object=inventoryCategoryOwner();
			if(barter) {
				var bh:Object=barterHeader(barter,p);
				return bh?bh:customTab(barter as DisplayObjectContainer,p,0);
			}
			if(!root || !("PlayerInventory_mc" in root) || !("ContainerInventory_mc" in root)) return null;
			for each(var side:Object in [root.PlayerInventory_mc,root.ContainerInventory_mc]) {
				if(!side) continue;
				var hdr:DisplayObject=childNamed(side,side==root.PlayerInventory_mc?"PlayerListHeader":"ContainerListHeader");
				for each(var name:String in ["LeftArrow","RightArrow","LeftHitBox_tf","RightHitBox_tf"]) {
					var obj:DisplayObject=childNamed(name.indexOf("HitBox")>=0?side:hdr,name);
					if(!obj || !obj.stage || !obj.visible) continue;
					var shown:Boolean=true;
					for(var n:DisplayObject=obj.parent;n;n=n.parent) if(!n.visible || n.alpha<=0) shown=false;
					if(!shown || (!obj.alpha && name.indexOf("HitBox")<0)) continue;
					var bounds:Rectangle=obj.getBounds(stage);bounds.inflate(5,8);
					if(bounds.contains(p.x,p.y)) return {obj:obj,event:name.indexOf("HitBox")>=0?MouseEvent.MOUSE_UP:"HeaderArrow::mouse_up"};
				}
			}
			return customTab(root as DisplayObjectContainer,p,0);
		}

		// Custom category strips: only visible, explicitly named tab/category/
		// filter controls with their own listener. Never synthesize both events.
		private function customTab(c:DisplayObjectContainer,p:Point,depth:int):Object
		{
			if(!c || depth>MAX_DEPTH) return null;
			for(var i:int=c.numChildren-1;i>=0;--i) {
				var d:DisplayObject=c.getChildAt(i);
				if(!d || !d.visible || d.alpha<=0 || d==this || d==parent) continue;
				var o:Object=d;
				if("entryList" in o && "selectedIndex" in o) continue;
				if(d is DisplayObjectContainer) {
					var nested:Object=customTab(d as DisplayObjectContainer,p,depth+1);
					if(nested) return nested;
				}
				var tag:String=(d.name+" "+getQualifiedClassName(d)).toLowerCase();
				if(!(/tab|category|filter/.test(tag)) || !visibleHit(d,p)) continue;
				if("enabled" in o && !o.enabled) continue;
				if(d.hasEventListener(MouseEvent.CLICK)) return {obj:d,event:MouseEvent.CLICK};
				if(d.hasEventListener(MouseEvent.MOUSE_UP)) return {obj:d,event:MouseEvent.MOUSE_UP};
			}
			return null;
		}

		private function activateHeader(hit:Object,p:Point):void
		{
			var obj:DisplayObject=hit.obj as DisplayObject;
			if(!obj || !obj.stage || hit.selected || !hit.event) return;
			if(hit.direct && hit.bounds) p=new Point(hit.bounds.x+hit.bounds.width*.5,hit.bounds.y+hit.bounds.height*.5);
			var local:Point=obj.globalToLocal(p);
			// Intentional navigation click must pass our own drag click guard,
			// but restore it for any subsequent synthetic item click.
			var oldSwallow:Boolean=swallowClick;
			var prior:int=hit.defTab?int(hit.owner[hit.selectionKey]):-1;
			swallowClick=false;
			try {
				if(hit.event=="HeaderArrow::mouse_up") obj.dispatchEvent(new Event(hit.event,true,true));
				else obj.dispatchEvent(new MouseEvent(hit.event,true,true,local.x,local.y));
				if(hit.defTab) {
					var now:int=int(hit.owner[hit.selectionKey]);
					// The installed onMyHeaderClick does not play audio, unlike
					// its onKeyUp. Only emit once on an actual selection change.
					if(now!=prior && hit.owner.BGSCodeObj && hit.owner.BGSCodeObj.PlaySound is Function) {
						var dir:int="soundDirection" in hit?int(hit.soundDirection):(now>prior?1:-1);
						hit.owner.BGSCodeObj.PlaySound(dir<0?"UIBarterHorizontalLeft":"UIBarterHorizontalRight");
					}
					log("DEF_UI: "+hit.selectionKey+" "+prior+" -> "+now+" "+hit.label);
				} else log("category: "+obj.name+" "+hit.event+(hit.direct?" (live tab)":""));
			} finally {swallowClick=oldSwallow;}
		}

		private function quantityTap(q:Object,p:Point):void
		{
			if(quantityAt(q,p)) return;
			var owner:Object=quantityOwner(q);
			if(!owner) {log("quantity: no verified accept/cancel owner");return;}
			var region:Rectangle=previewRegion(q);
			// Only a positive preview hit can accept a transfer. If a
			// custom layout has no verifiable preview region, cancel safely.
			if(region && region.contains(p.x,p.y)) {
				log("quantity: confirm preview tap");
				owner.onQuantityAccepted();
			} else {
				log("quantity: cancel outside preview");
				owner.onQuantityCanceled();
			}
		}

		private function noteQuantity(q:Object):void
		{
			if(!q) {if(quantitySeen) {seenQuantity=new Dictionary(true);quantitySeen=false;}return;}
			if(seenQuantity[q]) return;
			seenQuantity[q]=true;quantitySeen=true;
			var parts:Object=sliderParts(q);
			var quantityPreview:Rectangle=previewRegion(q);
			log("quantity open: "+getQualifiedClassName(q)+" owner="+(quantityOwner(q)!=null)+
				" slider="+(parts?DisplayObject(parts.track).getBounds(stage):"unavailable")+" preview="+quantityPreview);
		}

		private function promptAt(parentObj:DisplayObjectContainer,p:Point,depth:int=0):Object
		{
			if(!parentObj || depth>MAX_DEPTH) return null;
			for(var i:int=parentObj.numChildren-1;i>=0;--i) {
				var child:DisplayObject=parentObj.getChildAt(i);
				if(!child || !child.visible || child.alpha<=0 || child==this || child==parent) continue;
				var o:Object=child;
				if("ButtonVisible" in o && "ButtonDisabled" in o && "onTextClick" in o && visibleHit(child,p)) {
					return o;
				}
				if(child is DisplayObjectContainer) {
					var hit:Object=promptAt(child as DisplayObjectContainer,p,depth+1);
					if(hit) return hit;
				}
			}
			return null;
		}

		private function invokePrompt(prompt:Object,p:Point):int
		{
			if(!prompt || !prompt.ButtonVisible) return 3;
			var secondary:Boolean="SecondaryIconHolderInstance" in prompt && visibleHit(prompt.SecondaryIconHolderInstance as DisplayObject,p);
			if(secondary && (!("SecondaryButtonDisabled" in prompt) || prompt.SecondaryButtonDisabled)) return 3;
			if(!secondary && prompt.ButtonDisabled) return 3;
			var icon:Boolean=secondary || ("IconHolderInstance" in prompt && visibleHit(prompt.IconHolderInstance as DisplayObject,p));
			if(icon && helper && "PressPrompt" in helper) {
				var glyph:String=secondary?String(prompt.SecondaryControllerButton):String(prompt.ControllerButton);
				var iconObj:DisplayObject=(secondary?prompt.SecondaryIconHolderInstance:prompt.IconHolderInstance) as DisplayObject;
				var local:Point=iconObj.globalToLocal(p);
				var bounds:Rectangle=iconObj.getBounds(iconObj);
				if(bounds.width>0 && bounds.height>0 && helper.PressPrompt(glyph,
					Math.max(0,Math.min(1,(local.x-bounds.x)/bounds.width)),
					Math.max(0,Math.min(1,(local.y-bounds.y)/bounds.height)))) return 3;
				// A neutral tap on a composite glyph must not call an unrelated callback.
				if("JkhqrFKin".indexOf(glyph)>=0 && glyph.length==1) return 3;
			}
			if(!secondary) prompt.onTextClick(new MouseEvent(MouseEvent.CLICK));
			return 3;
		}

		private function clearPromptCapture():void
		{
			var driven:Boolean=promptStick.length>0;
			promptCapture=null;promptOrigin=null;promptStick="";
			if(driven && helper && "DrivePrompt" in helper) {try {helper.DrivePrompt();} catch(e:Error) {}}
		}

		private function capturePrompt(p:Point):Boolean
		{
			clearPromptCapture();
			var prompt:Object=promptAt(host as DisplayObjectContainer,p);
			if(!prompt) return false;
			promptCapture=prompt;promptOrigin=p.clone();
			var secondary:Boolean="SecondaryIconHolderInstance" in prompt && visibleHit(prompt.SecondaryIconHolderInstance as DisplayObject,p);
			var icon:DisplayObject=secondary?prompt.SecondaryIconHolderInstance as DisplayObject:("IconHolderInstance" in prompt?prompt.IconHolderInstance as DisplayObject:null);
			if(prompt.ButtonVisible && !(secondary?prompt.SecondaryButtonDisabled:prompt.ButtonDisabled) && visibleHit(icon,p)) {
				var glyph:String=secondary?String(prompt.SecondaryControllerButton):String(prompt.ControllerButton);
				if(glyph.length==1 && "FKin".indexOf(glyph)>=0) {
					promptStick=glyph;
					var r:Rectangle=icon.getBounds(stage);
					promptRadius=Math.max(28,Math.max(r.width,r.height)*1.5);
				}
			}
			return true;
		}

		public function promptTap(a_x:Number,a_y:Number,a_clientW:Number,a_clientH:Number):int
		{
			try {
				var p:Point=toStage(a_x,a_y,a_clientW,a_clientH);
				var prompt:Object=promptAt(host as DisplayObjectContainer,p);
				if(!prompt) return 0;
				return invokePrompt(prompt,p);
			} catch(e:Error) {log("promptTap: "+e.toString());}
			return 0;
		}

		private function inspectHint(c:DisplayObjectContainer,depth:int=0):Object
		{
			if(!c || depth>12 || !shown(c)) return null;
			for(var i:int=c.numChildren-1;i>=0;--i) {
				var d:DisplayObject=c.getChildAt(i),o:Object=d;
				if(!shown(d) || d==this || d==parent) continue;
				if("ButtonVisible" in o && "ButtonDisabled" in o && "ButtonText" in o &&
					o.ButtonVisible && !o.ButtonDisabled && o.onTextClick is Function &&
					/^\$*INSPECT$/i.test(String(o.ButtonText))) return o;
				if(d is DisplayObjectContainer) {var h:Object=inspectHint(d as DisplayObjectContainer,depth+1);if(h) return h;}
			}
			return null;
		}
		// Native event contract: Pipboy inventory handles R3 on release;
		// container exposes onInspect and checks its own visible hint.
		private function requestInspect(owner:Object,hint:Object):Boolean
		{
			if(!owner || confirmationState()) return false;
			if(hint && shown(hint as DisplayObject) && hint.ButtonVisible && !hint.ButtonDisabled && hint.onTextClick is Function) {
				hint.onTextClick(new MouseEvent(MouseEvent.CLICK));return true;
			}
			if(owner===currentPipboyPage() && inventoryPage()) {
				var list:Object=childNamed(owner,"List_mc");
				if(!list || !list.selectedEntry || list.disableInput || list.disableSelection ||
					!(owner.ProcessUserEvent is Function)) return false;
				return Boolean(owner.ProcessUserEvent("R3",false));
			}
			if(owner.onInspect is Function && "ContainerList_mc" in owner) {
				if(activeQuantity() || validTrade(tradeOwner(owner as DisplayObjectContainer))) return false;
				var focus:Object=stage.focus;
				if(!focus || !("selectedEntry" in focus) || !focus.selectedEntry || focus.disableInput) return false;
				var display:DisplayObject=owner as DisplayObject;
				if(!(display is DisplayObjectContainer) || !DisplayObjectContainer(display).contains(stage.focus)) return false;
				owner.onInspect();return true;
			}
			return false;
		}
		private function previewInspect(p:Point):Object
		{
			if(confirmationState() || promptAt(host as DisplayObjectContainer,p)) return null;
			var root:Object=menuRoot(),page:Object=currentPipboyPage();
			if(page && inventoryPage()) {
				if(!inventoryHit(p)) return null;
				// Positive preview rectangle, not the entire blank inventory page.
				var d:DisplayObject=childNamed(page,"ItemCard_mc");
				var list:DisplayObject=childNamed(page,"List_mc");
				if(!list || !shown(list)) return null;
				var lb:Rectangle=list.getBounds(stage);
				// Native model is not a child of ItemCard_mc. Use the right-hand
				// preview area, excluding list, header and footer.
				if(!(d && visibleHit(d,p)) && !(p.x>lb.right && p.x<stage.stageWidth*.94 &&
					p.y>Math.max(lb.top,stage.stageHeight*.16) && p.y<Math.min(lb.bottom,stage.stageHeight*.78))) return null;
			} else {
				var lootOwner:Object=inventoryCategoryOwner();
				if(lootOwner) root=lootOwner;
				if(tradeHit(p)) return null;
				var region:Rectangle=previewRegion(null,root);
				if(!region || !region.contains(p.x,p.y)) return null;
			}
			var hint:Object=inspectHint(host as DisplayObjectContainer);
			var owner:Object=page?page:root;
			if(!hint && !(owner && (owner===page ? owner.ProcessUserEvent is Function : owner.onInspect is Function))) return null;
			var selection:Object=owner===page?childNamed(owner,"List_mc"):stage.focus;
			if(owner!==page && "PlayerInventory_mc" in owner && "ContainerList_mc" in owner &&
				selection!==owner.ContainerList_mc && selection!==childNamed(owner.PlayerInventory_mc,"PlayerList_mc")) return null;
			if(!selection || !("selectedEntry" in selection) || !selection.selectedEntry || selection.disableInput || selection.disableSelection) return null;
			return {hint:hint,owner:owner,list:selection,entry:selection.selectedEntry};
		}
		private function inventorySelection():Object
		{
			if(!inventoryPage() || confirmationState()) return null;
			var page:Object=currentPipboyPage(),list:Object=childNamed(page,"List_mc");
			if(!list || !shown(list as DisplayObject) || list.disableInput || list.disableSelection || !list.selectedEntry) return null;
			return {page:page,list:list,entry:list.selectedEntry,index:list.selectedIndex};
		}
		private function sameInventorySelection():Boolean
		{
			var a:Object=nativePreviewSelection,b:Object=inventorySelection();
			return a && b && a.page===b.page && a.list===b.list && a.entry===b.entry && a.index==b.index;
		}
		private function inventoryPage():Boolean
		{
			var page:Object=currentPipboyPage();
			var root:Object=menuRoot();
			if(!page || !root || !("DataObj" in root) || !root.DataObj || int(root.DataObj.CurrentPage)!=1 || activeQuantity()) return false;
			var list:Object=childNamed(page,"List_mc");
			if(!listCapable(list) || !("selectedEntry" in list) || !(page.ProcessUserEvent is Function)) return false;
			if("ModalFadeRect_mc" in page && page.ModalFadeRect_mc && page.ModalFadeRect_mc.visible) return false;
			return true;
		}

		private function inventoryHit(p:Point):Boolean
		{
			if(!inventoryPage() || headerHit(p,false) || promptAt(host as DisplayObjectContainer,p)) return false;
			var page:DisplayObjectContainer=currentPipboyPage();
			if(entryAt(page,p,0)) return false;
			var lists:Array=[];collect(page,0,lists);
			for each(var list:Object in lists) if(list.bounds.contains(p.x,p.y)) return false;
			// Model itself is native 3D, not a Flash display object. The C++ side
			// additionally checks the live model centre and renderer state.
			return true;
		}

		// LevelUpMenu v28: public GridView_mc.MoveGrid, gridEntries,
		// selectedPerkEntry/Clip and ProcessUserEvent. Selection itself is
		// protected; its registered PerkAnimHolder::mouse_over event is the
		// supported route, gated by the grid's write-only platform property.
		// Installed MainMenu.swf exposes these public panels; its private
		// strCurrentState/isConfirming are never written or invoked.
		private function mainRoot():Object
		{
			var o:Object=menuRoot();
            if(o && "MainPanel_mc" in o && "ButtonHintBar_mc" in o && "ProcessUserEvent" in o) return o;
            if(host && "MainPanel_mc" in host && "ButtonHintBar_mc" in host && "ProcessUserEvent" in host) return host;
            return null;
		}
        private function terminalRoot():Object {
            var root:Object=menuRoot();
            if(root is DisplayObjectContainer && getQualifiedClassName(root).indexOf("TerminalMenu")>=0) return root;
            if(host is DisplayObjectContainer && getQualifiedClassName(host).indexOf("TerminalMenu")>=0) return host;
            return null;
        }
		private function favoritesRoot():Object
		{
			var o:Object=menuRoot();
			return o && getQualifiedClassName(o).indexOf("FavoritesMenu")>=0 &&
				"Cross_mc" in o && o.Cross_mc && o.Cross_mc.GetEntryClip is Function?o:null;
		}
		private function shown(o:DisplayObject):Boolean
		{
			if(!o || !o.stage) return false;
			for(var n:DisplayObject=o;n;n=n.parent) if(!n.visible || n.alpha<=0) return false;
			return true;
		}
		// Only inspect known modal holders and active focus ancestors; no full
		// movie-tree scan on idle frames. Unknown modal state consumes touch.
		private function mainConfirmActive(root:Object,d:DisplayObject):Boolean
		{
			if(!shown(d)) return false;
			var panel:DisplayObjectContainer=d as DisplayObjectContainer;
			var f:DisplayObject=stage?stage.focus:null;
			if(f && panel && (f===panel || panel.contains(f))) return true;
			if("MessageBoxIsActive" in root && root.MessageBoxIsActive) return true;
            // Focus may be the row, text field or child of the active list.
            // Only disregard the inactive confirmation holder for a proven
            // enabled list outside it, never when focus belongs to the modal.
            for(var n:DisplayObject=f;n && n!==root;n=n.parent) {
                if(listCapable(n) && !Object(n).disableInput && !Object(n).disableSelection &&
                    root is DisplayObjectContainer && DisplayObjectContainer(root).contains(n) &&
                    (!panel || !panel.contains(n))) return false;
            }
			return true;
		}
		private function confirmationState():Object
		{
			var root:Object=menuRoot(),page:Object=currentPipboyPage();
			var map:Object=mapDialog();
			if(map) return {kind:"map",owner:map.page,panel:map.box};
			var q:Object=activeQuantity();
			if(q) return {kind:"quantity",owner:quantityOwner(q),panel:q};
			var perk:Object=perkRoot(root as DisplayObjectContainer);
			if(perk && perkConfirming(perk)) return {kind:"perk",owner:perk,panel:perk.PerkInfo_mc};
			for each(var owner:Object in [root,page,host]) {
				if(!owner) continue;
				if(getQualifiedClassName(owner).indexOf("MessageBoxMenu")>=0 ||
					getQualifiedClassName(owner).indexOf("ExamineConfirmMenu")>=0)
					return {kind:"native",owner:owner,panel:owner};
				for each(var name:String in ["ConfirmPanel_mc","ConfirmationPanel_mc","ConfirmMenu_mc",
					"MessageBox_mc","MessageHolder_mc","ModalFadeRect_mc","RemapPrompt_mc","BlackLoading_mc"]) {
					var d:DisplayObject=childNamed(owner,name);
					if(!shown(d)) continue;
					if(name=="MessageHolder_mc" && d is DisplayObjectContainer && !DisplayObjectContainer(d).numChildren) continue;
					if(name=="ConfirmPanel_mc" && mainRoot() && !mainConfirmActive(mainRoot(),d)) continue;
					return {kind:name=="ConfirmPanel_mc" && mainRoot()?"main":"blocked",
						owner:owner,panel:d,frame:d is MovieClip?MovieClip(d).currentFrame:0,
						state:"confirmState" in d?String(Object(d).confirmState):""};
				}
				if("MessageBoxIsActive" in owner && owner.MessageBoxIsActive)
					return {kind:"blocked",owner:owner,panel:null};
			}
			return null;
		}
		private function sameConfirmation(a:Object,b:Object):Boolean
		{
			if(!a || !b) return !a && !b;
			return a.kind==b.kind && a.owner===b.owner && a.panel===b.panel &&
				a.frame==b.frame && a.state==b.state;
		}
		private function confirmationEntry(c:Object,p:Point):Object
		{
			if(!c || c.kind!="native") return null;
			var hit:Object=entryAt(c.panel as DisplayObjectContainer,p,0);
			if(!hit || !hit.list.entryList || hit.index<0 || hit.index>=hit.list.entryList.length) return null;
			return {list:hit.list,index:hit.index,data:hit.list.entryList[hit.index]};
		}
		private function mainState(root:Object):String
		{
			var sig:String="";
			for each(var name:String in ["ConfirmPanel_mc","RemapPrompt_mc","BlackLoading_mc",
				"MainPanel_mc","SaveLoadHolder_mc","CharacterSelectList_mc","SettingsPanel_mc",
				"OptionsPanel_mc","ControlsPanel_mc","HelpPanel_mc","DLCPanel_mc",
				"InstalledContentPanel_mc","ModManager_mc","LoginHolder_mc"]) {
				var d:DisplayObject=childNamed(root,name);
				if(shown(d) && (name!="ConfirmPanel_mc" || mainConfirmActive(root,d))) {
					sig+=name+":"+((name=="ConfirmPanel_mc" || name=="RemapPrompt_mc" || name=="BlackLoading_mc") && d is MovieClip?MovieClip(d).currentFrame:"")+";";
					if(name=="ConfirmPanel_mc" && "confirmState" in d) sig+=String(Object(d).confirmState)+";";
				}
			}
			return sig;
		}
		private function mainPanel(root:Object,p:Point=null):DisplayObjectContainer
		{
			// The engine focuses the active list. Do not send row actions to
			// background panels underneath settings, a confirmation or MCM.
			var f:DisplayObject=stage.focus;
			var fallback:DisplayObjectContainer=null;
			var count:int=0,hitCount:int=0;
			var hitPanel:DisplayObjectContainer=null;
			for each(var name:String in ["SaveLoadHolder_mc","CharacterSelectList_mc","SettingsPanel_mc",
				"OptionsPanel_mc","ControlsPanel_mc","HelpPanel_mc","DLCPanel_mc","InstalledContentPanel_mc","MainPanel_mc"]) {
				var c:DisplayObjectContainer=childNamed(root,name) as DisplayObjectContainer;
				if(shown(c)) {if(f && (c==f || c.contains(f)) && (!p || menuListHit(c,p))) return c;
					if(p && menuListHit(c,p)) {if(hitPanel && hitPanel.contains(c)) hitPanel=c;
						else if(!hitPanel || !c.contains(hitPanel)) {hitPanel=c;++hitCount;}}
					fallback=c;++count;}
			}
			if(hitCount==1) return hitPanel;
			if(count==1) return fallback;
			return null;
		}
		private function listCapable(o:Object):Boolean
		{
			return o && "selectedIndex" in o && "entryList" in o &&
				(("GetClipByIndex" in o && o.GetClipByIndex is Function && "numListItems" in o) || childNamed(o,"EntryHolder_mc") is DisplayObjectContainer);
		}
		// Bethesda's border defines the list extent, even when alpha is zero.
		// Text and icon art alone is not a reliable row hitbox.
		private function listRegion(o:Object,padLeft:Boolean=false):Rectangle
		{
			var d:DisplayObject=o as DisplayObject;
			if(!shown(d)) return null;
			var border:DisplayObject=childNamed(o,"border");
			var r:Rectangle=border && border.stage?border.getBounds(stage):d.getBounds(stage);
			if(r.width<=0 || r.height<=0) return null;
			if(padLeft) {
				var left:Number=Math.min(28,Math.max(0,r.x));
				r.x-=left;r.width+=left;
			}
			return r;
		}
		private function listEntryHit(o:Object,p:Point):Object
		{
			if(!listCapable(o) || !shown(o as DisplayObject) || o.disableInput || o.disableSelection) return null;
			var holder:DisplayObjectContainer=childNamed(o,"EntryHolder_mc") as DisplayObjectContainer;
			var nativeClips:Boolean="GetClipByIndex" in o && o.GetClipByIndex is Function && "numListItems" in o;
			var count:int=Math.max(0,Math.min(512,nativeClips?int(o.numListItems):holder?holder.numChildren:0));
			var page:DisplayObjectContainer=currentPipboyPage();
			var listDisplay:DisplayObject=o as DisplayObject;
			var pipList:Boolean=page && (page===listDisplay || page.contains(listDisplay));
			var fullRows:Boolean=pipList || mainRoot()!=null || (barterSwipe && barterSwipe.list===o);
			var region:Rectangle=fullRows?listRegion(o,pipList):null;
			for(var j:int=0;j<count;++j) {
				var entry:DisplayObject=nativeClips?o.GetClipByIndex(j) as DisplayObject:holder.getChildAt(j);
				if(!shown(entry)) continue;
				var hit:Boolean=visibleHit(entry,p);
				if(!hit && region && region.contains(p.x,p.y)) {
					var rowBorder:DisplayObject=childNamed(entry,"border");
					var row:Rectangle=rowBorder && rowBorder.stage?rowBorder.getBounds(stage):entry.getBounds(stage);
					hit=p.y>=Math.max(region.top,row.top) && p.y<Math.min(region.bottom,row.bottom);
				}
				if(!hit) continue;
				var idx:int="itemIndex" in entry?int(Object(entry).itemIndex):-1;
				if(idx<0 && o.GetEntryFromClipIndex is Function) idx=int(o.GetEntryFromClipIndex(j));
				if(idx>=0 && o.entryList && idx<o.entryList.length && o.entryList[idx]!=null) return {list:o,index:idx};
			}
			return null;
		}
		private function mainControlHit(c:DisplayObjectContainer,p:Point,depth:int=0):Object
		{
			if(!c || !shown(c) || depth>7 || listCapable(c)) return null;
			for(var i:int=c.numChildren-1;i>=0;--i) {
				var d:DisplayObject=c.getChildAt(i);
				if(!shown(d) || d===this || listCapable(d)) continue;
				if(d is DisplayObjectContainer) {
					var nested:Object=mainControlHit(d as DisplayObjectContainer,p,depth+1);if(nested) return nested;
				}
				var o:Object=d;
				if(!visibleHit(d,p) || ("enabled" in o && !o.enabled) || ("mouseEnabled" in o && !o.mouseEnabled)) continue;
				var tag:String=(d.name+" "+getQualifiedClassName(d)).toLowerCase();
				if(!(/button|menuentry|menuitem/.test(tag)) || /holder|hintbar|background/.test(tag)) continue;
				if(d.hasEventListener(MouseEvent.CLICK)) return {control:d,event:MouseEvent.CLICK};
				if(d.hasEventListener(MouseEvent.MOUSE_UP)) return {control:d,event:MouseEvent.MOUSE_UP};
			}
			return null;
		}
		private function menuListHit(c:DisplayObjectContainer,p:Point):Object
		{
			if(!c || !shown(c)) return null;
			var h:Object=entryAt(c,p,0);
			return h?h:mainControlHit(c,p);
		}
		private function promptIdentity(p:Point):Object
		{
			var h:Object=promptAt(host as DisplayObjectContainer,p);
			if(!h || !h.ButtonVisible) return null;
			var secondary:Boolean="SecondaryIconHolderInstance" in h && visibleHit(h.SecondaryIconHolderInstance as DisplayObject,p);
			return {hint:h,secondary:secondary,label:String(h.ButtonText),
				glyph:secondary?String(h.SecondaryControllerButton):String(h.ControllerButton),
				disabled:secondary?(!("SecondaryButtonDisabled" in h)||h.SecondaryButtonDisabled):h.ButtonDisabled};
		}
		private function samePrompt(a:Object,b:Object):Boolean
		{
			return a && b && !a.disabled && !b.disabled && a.hint===b.hint &&
				a.secondary==b.secondary && a.label==b.label && a.glyph==b.glyph;
		}
		private function favoriteHit(root:Object,p:Point):Object
		{
			if(!root || !shown(root.Cross_mc as DisplayObject)) return null;
			for(var i:int=0;i<12;++i) {
				var clip:DisplayObject=root.Cross_mc.GetEntryClip(i) as DisplayObject;
				if(visibleHit(clip,p)) return {index:i,clip:clip};
			}
			return null;
		}
		private function menuBegin(root:Object,p:Point,favorites:Boolean):void
		{
			releaseScroll();
			var prompt:Object=promptIdentity(p);
			var modal:Boolean=!favorites && confirmationAtDown!=null;
			var panel:DisplayObjectContainer=favorites?null:modal?
				(confirmationAtDown.kind=="main"?confirmationAtDown.panel as DisplayObjectContainer:null):mainPanel(root,p);
			var hit:Object=prompt?null:favorites?favoriteHit(root,p):menuListHit(panel,p);
			if(!favorites && !modal && !hit && !prompt) {
				var focused:DisplayObjectContainer=stage.focus as DisplayObjectContainer;
				if(focused && shown(focused) && root is DisplayObjectContainer && DisplayObjectContainer(root).contains(focused)) {
					hit=menuListHit(focused,p);if(hit) panel=focused;
				}
			}
			if(!favorites && !hit && !prompt) log("main: capture miss stage "+int(p.x)+","+int(p.y)+
				" panel="+(panel?panel.name:"none")+" modal="+modal+" focus="+(stage.focus?stage.focus.name:"none"));
			var data:Object=null;
			if(hit && !favorites && hit.list && hit.list.entryList && hit.index<hit.list.entryList.length) data=hit.list.entryList[hit.index];
			menuGesture={root:root,favorites:favorites,modal:modal,panel:panel,hit:hit,data:data,
				prompt:prompt,state:favorites?"":mainState(root),focus:stage.focus,dragged:false,ended:false,last:p.clone()};
			if(!favorites && !modal && !prompt && panel) {
                pick(p,panel);
                if(targetObj && targetObj!==panel && !panel.contains(targetObj)) releaseScroll();
			}
		}
		private function menuMove(p:Point):void
		{
			var g:Object=menuGesture;
			if(!g || g.ended) return;
			g.dragged=true;swallowClick=true;
            // p and last are already in stage pixels. Do not divide by the
            // client-to-stage scale again. Flush once on the movie frame.
            if(!g.favorites && !g.modal && !g.prompt && targetObj && g.panel) {
                pendingScroll+=g.last.y-p.y;
            }
			g.last.x=p.x;g.last.y=p.y;
		}
		private function menuTap(root:Object,p:Point):int
		{
			var g:Object=menuGesture;menuGesture=null;
			if(!g || !g.ended || g.dragged || g.root!==root) {log("main/favorites: missing or invalid tap session");return 3;}
			if(g.favorites) {
				var f:Object=favoriteHit(root,p);
				if(f && g.hit && f.clip===g.hit.clip && f.index==g.hit.index) {
					var cross:Object=root.Cross_mc;
					cross.selectedIndex=f.index;
					if(int(cross.selectedIndex)==f.index && cross.selectedEntry && cross.SelectItem is Function) {
						cross.SelectItem();log("favorites: native slot "+f.index);
					}
				} else if(samePrompt(g.prompt,promptIdentity(p))) invokePrompt(g.prompt.hint,p);
				return 3;
			}
			if(mainState(root)!=g.state) {log("main: panel state changed");return 3;}
			if(g.prompt) {
				var current:Object=promptIdentity(p);
				if(samePrompt(g.prompt,current)) {
					// Primary hint's own callback is synchronous, retaining native
					// confirmation, cancel and settings logic without queued A.
					if(!current.secondary) current.hint.onTextClick(new MouseEvent(MouseEvent.CLICK));
					else invokePrompt(current.hint,p);
					log("main menu: native prompt "+current.label);
				}
				return 3;
			}
			if(!g.panel || !shown(g.panel as DisplayObject) || (g.modal && (!confirmationAtDown || confirmationAtDown.kind!="main" || confirmationAtDown.panel!==g.panel))) {
				log("main: no stable active panel");return 3;
			}
			var active:DisplayObjectContainer=g.modal?g.panel:mainPanel(root,p);
			if(active!==g.panel && !(g.panel===g.focus && stage.focus===g.focus) &&
				!(active && (active.contains(g.panel) || g.panel.contains(active)))) {log("main: active panel changed");return 3;}
			var h:Object=menuListHit(g.panel,p);
			if(h && g.hit && h.control && h.control===g.hit.control && h.event==g.hit.event) {
				var control:DisplayObject=h.control as DisplayObject;
				var local:Point=control.globalToLocal(p);
				control.dispatchEvent(new MouseEvent(h.event,true,true,local.x,local.y));
				log("main menu: native control "+control.name);return 3;
			}
			if(!h || !g.hit || !h.list || h.list!==g.hit.list || h.index!=g.hit.index || !g.data ||
				!h.list.entryList || h.index>=h.list.entryList.length || h.list.entryList[h.index]!==g.data ||
				h.list.disableInput || h.list.disableSelection) return 3;
			if(h.list is flash.display.InteractiveObject) stage.focus=h.list as flash.display.InteractiveObject;
			h.list.selectedIndex=h.index;
			if(int(h.list.selectedIndex)==h.index && h.list.entryList[h.index]===g.data) {
				if(h.list.onEntryPress is Function) h.list.onEntryPress(new MouseEvent(MouseEvent.CLICK));
				else h.list.dispatchEvent(new Event("BSScrollingList::itemPress",true,true));
				log("main menu: native list "+h.list.name+" entry "+h.index);
			}
			return 3;
		}

		private function perkRoot(c:DisplayObjectContainer,depth:int=0):Object
		{
			if(!c || depth>5 || !c.visible || c.alpha<=0 || c==this || c==parent) return null;
			var o:Object=c;
			if("GridView_mc" in o && "PerkInfo_mc" in o && "ButtonHintBar_mc" in o &&
				"ProcessUserEvent" in o && "uiPlatform" in o && "perkCount" in o) return o;
			// Do not scan unrelated menus' display trees on every gesture.
			if(depth==0 && getQualifiedClassName(c).indexOf("LevelUpMenu")<0 &&
				!("Menu_mc" in c)) return null;
			for(var i:int=0;i<Math.min(c.numChildren,32);++i) {
				var child:DisplayObjectContainer=c.getChildAt(i) as DisplayObjectContainer;
				if(child) {var found:Object=perkRoot(child,depth+1);if(found) return found;}
			}
			return null;
		}

		private function perkConfirming(root:Object):Boolean
		{
			var confirm:DisplayObject=childNamed(root.PerkInfo_mc,"Confirm_tf");
			return confirm && confirm.visible && root.PerkInfo_mc.visible;
		}

		private function perkPromptKey(prompt:Object):String
		{
			if(!prompt || !("PCKey" in prompt)) return "";
			var key:String=String(prompt.PCKey).toLowerCase().replace(/[^a-z]/g,"");
			if(key=="enter") return "Accept";
			if(key=="tab") return "Cancel";
			if(key=="ctrl" || key=="control") return "PrevPerk";
			if(key=="alt") return "NextPerk";
			return "";
		}

		private function perkPrompt(root:Object,action:String,c:DisplayObjectContainer=null,depth:int=0):Object
		{
			if(!c) c=root.ButtonHintBar_mc as DisplayObjectContainer;
			if(!c || !c.stage || !c.visible || c.alpha<=0 || depth>7) return null;
			var o:Object=c;
			if("ButtonVisible" in o && "ButtonDisabled" in o && "onTextClick" in o &&
				perkPromptKey(o)==action && o.ButtonVisible && !o.ButtonDisabled) return o;
			for(var i:int=0;i<Math.min(c.numChildren,64);++i) {
				var child:DisplayObjectContainer=c.getChildAt(i) as DisplayObjectContainer;
				if(child) {var found:Object=perkPrompt(root,action,child,depth+1);if(found) return found;}
			}
			return null;
		}

		private function perkHit(root:Object,p:Point):Object
		{
			var grid:Object=root.GridView_mc;
			var holder:DisplayObjectContainer=childNamed(grid,"PerksHolder_mc") as DisplayObjectContainer;
			if(!grid || !holder || !holder.stage || !holder.visible || !grid.visible || !("gridEntries" in grid)) return null;
			var rows:Array=grid.gridEntries as Array;
			if(!rows) return null;
			// Prefer the exact border hitArea assigned by PerkAnimHolder.
			var best:Object=null,bestScore:Number=Number.POSITIVE_INFINITY;
			for(var i:int=0;i<Math.min(holder.numChildren,256);++i) {
				var clip:DisplayObject=holder.getChildAt(i),o:Object=clip;
				if(!clip.visible || clip.alpha<=0 || clip.name.indexOf("PerkAnim_")!=0 ||
					!("row" in o) || !("col" in o)) continue;
				// Live clip names are authoritative before GetClipByRowCol
				// initializes their row/col properties; validate both.
				var match:Array=/^PerkAnim_(\d+)_(\d+)$/.exec(clip.name);
				if(!match) continue;
				var row:int=int(match[1]),col:int=int(match[2]);
				if(row<0 || row>=rows.length || !rows[row] || col<0 || col>=rows[row].length || !rows[row][col]) continue;
				var border:DisplayObject=childNamed(o,"border");
				var r:Rectangle=border && border.stage?border.getBounds(stage):clip.getBounds(stage);
				if(r.width<=0 || r.height<=0 || !r.contains(p.x,p.y)) continue;
				var score:Number=Point.distance(p,new Point(r.x+r.width*.5,r.y+r.height*.5));
				if(score<bestScore) {best={clip:clip,row:row,col:col,entry:rows[row][col]};bestScore=score;}
			}
			return best;
		}

		private function perkSelect(root:Object,hit:Object):Boolean
		{
			var grid:Object=root.GridView_mc;
			if(!hit || !hit.clip.stage || perkConfirming(root) || !grid.visible) return false;
			if(grid.selectedPerkClip==hit.clip && grid.selectedPerkEntry==hit.entry) return true;
			var previous:uint=uint(root.uiPlatform);
			// Only the grid's private hover gate is changed. No SetPlatform
			// broadcast, no native device change and no permanent UI override.
			try {
				grid.platform=0; // PLATFORM_PC_KB_MOUSE, verified in supplied ABC
				hit.clip.dispatchEvent(new Event("PerkAnimHolder::mouse_over",true,true));
			} finally {grid.platform=previous;}
			var ok:Boolean=grid.selectedPerkClip==hit.clip && grid.selectedPerkEntry==hit.entry;
			log("perk: select row="+hit.row+" col="+hit.col+" ok="+ok);
			return ok;
		}

		private function perkAction(root:Object,action:String,confirming:Boolean,entry:Object):void
		{
			if(!root || perkConfirming(root)!=confirming || root.GridView_mc.selectedPerkEntry!==entry) return;
			var enabledPrompt:Object=perkPrompt(root,action);
			if(!enabledPrompt) return;
			if(action=="Accept") {
				if(!entry || entry.available!==true || !(Number(root.perkCount)>0)) return;
				// ButtonText is the native unlocalized BSButtonHintData string:
				// "$$Choose (N)" before confirmation and "$ACCEPT" during it.
				// If modded UI disagrees with Confirm_tf, fail closed.
				var label:String=String(enabledPrompt.ButtonText).toUpperCase();
				if(confirming?label!="$ACCEPT":label.indexOf("$$CHOOSE (")!=0) {
					log("perk: rejected ambiguous purchase state "+label);
					return;
				}
				// Native ProcessUserEvent first enters confirmation, then
				// accepts only on a separate intentional release.
				var oldSwallow:Boolean=swallowClick;
				swallowClick=false;
				try {root.ProcessUserEvent("Accept",false);}
				finally {swallowClick=oldSwallow;}
				log("perk: "+(confirming?"accept":"choose")+" native action");
			} else if(action=="Cancel") {
				// LevelUpMenu remembers Cancel press, then acts on release.
				root.ProcessUserEvent("Cancel",true);
				root.ProcessUserEvent("Cancel",false);
				log("perk: cancel native action");
			} else if(!confirming && entry && (action=="PrevPerk" || action=="NextPerk")) {
				root.ProcessUserEvent(action,false);
				log("perk: rank preview "+action);
			}
		}

		private function perkBegin(root:Object,p:Point):void
		{
			clearPromptCapture();velocity=0;pendingScroll=0;flingRemaining=0;
			target=null;targetObj=null;targetKind=0;swallowClick=false;
			var confirming:Boolean=perkConfirming(root);
			var grid:Object=root.GridView_mc,entry:Object=grid.selectedPerkEntry;
			var prompt:Object=promptAt(root.ButtonHintBar_mc as DisplayObjectContainer,p);
			var action:String=perkPromptKey(prompt);
			var info:DisplayObject=childNamed(root.PerkInfo_mc,"Background_mc");
			var mode:String=action.length?"prompt":confirming?"modal":visibleHit(info,p)?"rank":
				(grid.visible && p.x>=0 && p.x<=stage.stageWidth && p.y>=0 && p.y<=stage.stageHeight?"grid":"blocked");
			var hit:Object=mode=="grid"?perkHit(root,p):null;
			perkGesture={root:root,grid:grid,entry:entry,confirming:confirming,
				mode:mode,action:action,prompt:prompt,hit:hit,start:p.clone(),last:p.clone(),
				dragged:false,axis:0,ended:false,panFrom:null,panTo:null};
		}

		private function perkMove(p:Point):void
		{
			var g:Object=perkGesture;
			if(!g || g.ended) return;
			g.dragged=true;swallowClick=true;
			if(!g.grid.stage || !g.grid.visible || perkConfirming(g.root)!=g.confirming || g.confirming) return;
			var dx:Number=p.x-g.start.x,dy:Number=p.y-g.start.y;
			if(g.mode=="rank" && g.axis==0) {
				if(Math.abs(dx)>=1.5*Math.abs(dy) && Math.abs(dx)>=12) g.axis=1;
				else if(Math.abs(dy)>=1.2*Math.abs(dx) && Math.abs(dy)>=12) g.axis=2;
				else if(Math.sqrt(dx*dx+dy*dy)>=30) g.axis=2;
			}
			if(g.mode!="grid" && !(g.mode=="rank" && g.axis==2)) return;
            if(g.grid.MoveGrid is Function) {
                if(!g.panFrom) g.panFrom=g.last.clone();
                g.panTo=p.clone();
            }
            g.last=p.clone();
		}

        private function flushPerkMotion():void {
            var g:Object=perkGesture;
            if(!g || !g.panFrom || !g.panTo) return;
            var from:Point=g.panFrom,to:Point=g.panTo;
            g.panFrom=null;g.panTo=null;
            if(g.ended || g.confirming || !shown(g.grid as DisplayObject) ||
                g.root!==perkRoot(menuRoot() as DisplayObjectContainer) || g.root.GridView_mc!==g.grid ||
                perkConfirming(g.root)!=g.confirming || !(g.grid.MoveGrid is Function)) return;
            var gridDisplay:DisplayObject=g.grid as DisplayObject;
            var parentDisplay:DisplayObject=gridDisplay.parent;
            if(!parentDisplay) return;
            var a:Point=parentDisplay.globalToLocal(from),b:Point=parentDisplay.globalToLocal(to);
            if(isFinite(b.x-a.x) && isFinite(b.y-a.y)) g.grid.MoveGrid(b.x-a.x,b.y-a.y,false);
        }

		private function perkEnd(p:Point):void
		{
			var g:Object=perkGesture;
			if(!g) return;
            if(g.dragged) {perkMove(p);flushPerkMotion();}
			g.ended=true;g.endMs=getTimer();
			if(!g.dragged) return; // the recognizer supplies a separate Tap
			perkGesture=null;swallowClick=true;
			var dx:Number=p.x-g.start.x,dy:Number=p.y-g.start.y;
			if(g.mode=="rank" && g.axis==1 && Math.abs(dx)>=Math.max(44,stage.stageWidth*.045) &&
				Math.abs(dx)>=1.5*Math.abs(dy) && !g.confirming)
				perkAction(g.root,dx<0?"NextPerk":"PrevPerk",false,g.entry);
		}

		private function perkTap(root:Object,p:Point):int
		{
			var g:Object=perkGesture;perkGesture=null;
			try {
				if(!g || !g.ended || getTimer()-g.endMs>350 || g.dragged || g.root!==root || g.grid!==root.GridView_mc ||
					perkConfirming(root)!=g.confirming || g.grid.selectedPerkEntry!==g.entry) return 3;
				if(g.mode=="prompt") {
					var prompt:Object=promptAt(root.ButtonHintBar_mc as DisplayObjectContainer,p);
					if(prompt && prompt===g.prompt && perkPromptKey(prompt)==g.action && prompt.ButtonVisible && !prompt.ButtonDisabled)
						perkAction(root,g.action,g.confirming,g.entry);
				} else if(g.mode=="grid" && !g.confirming) {
					var hit:Object=perkHit(root,p);
					if(!hit || !g.hit || hit.clip!==g.hit.clip || hit.entry!==g.hit.entry) return 3;
					// First tap selects. Re-tapping the selected cell can
					// open confirmation but cannot accept a purchase.
					if(g.entry===hit.entry && g.grid.selectedPerkClip===hit.clip)
						perkAction(root,"Accept",false,hit.entry);
					else perkSelect(root,hit);
				}
			} catch(e:Error) {log("perk: tap rejected "+e);}
			return 3; // never fall through to a synthetic raw click
		}

		private function examineRoot(c:DisplayObjectContainer,depth:int=0):Object
		{
			if(!c || depth>6 || !c.visible || c.alpha<=0 || c==this) return null;
			var o:Object=c;
			if("ItemCatcher" in o && "BGSCodeObj" in o && "AllowRotate" in o && o.AllowRotate is Function) return o;
			for(var i:int=0;i<Math.min(c.numChildren,64);++i) {
				var child:DisplayObjectContainer=c.getChildAt(i) as DisplayObjectContainer;
				if(child) {var hit:Object=examineRoot(child,depth+1);if(hit) return hit;}
			}
			return null;
		}
		private function isInspect(root:Object):Boolean
		{
			var clip:MovieClip=root as MovieClip;
			return root && (("inspectMode" in root && root.inspectMode===true) ||
				("_inspectMode" in root && root._inspectMode===true) ||
				(clip && clip.currentFrameLabel=="InspectMode"));
		}
		private function examineHit(p:Point):Boolean
		{
			var root:Object=examineRoot(menuRoot() as DisplayObjectContainer);
			if(!root || confirmationState()) return false;
			var inspect:Boolean=isInspect(root);
			if(!inspect && (!(root.AllowRotate is Function) || !root.AllowRotate())) return false;
			if("enteringText" in root && root.enteringText) return false;
			var catcher:DisplayObject=root.ItemCatcher as DisplayObject;
			if(promptAt(root as DisplayObjectContainer,p) || entryAt(root as DisplayObjectContainer,p,0)) return false;
			var inCatcher:Boolean=catcher && catcher.stage && catcher.getBounds(stage).contains(p.x,p.y);
			// Controller mode may hide the mouse catcher although the 3D view
			// remains active. Only inspect mode may use its hidden bounds.
			if(!inspect && !visibleHit(catcher,p)) return false;
			var inspectArea:Rectangle=new Rectangle(stage.stageWidth*.18,stage.stageHeight*.09,stage.stageWidth*.68,stage.stageHeight*.79);
			if(inspect && !inCatcher && !inspectArea.contains(p.x,p.y)) return false;
			var lists:Array=[];
			collect(root as DisplayObjectContainer,0,lists);
			for each(var list:Object in lists) if(list.bounds.contains(p.x,p.y)) return false;
			return true;
		}

		private function findMapDialog(c:DisplayObjectContainer,depth:int=0):Object
		{
			if(!c || !c.visible || !c.stage || depth>4) return null;
			var o:Object=c;
			if("BGRect_mc" in o && "Body_tf" in o && "List_mc" in o && "buttonArray" in o) return o;
			for(var i:int=0;i<Math.min(c.numChildren,32);++i) {
				var child:DisplayObjectContainer=c.getChildAt(i) as DisplayObjectContainer;
				if(child) {var box:Object=findMapDialog(child,depth+1);if(box) return box;}
			}
			return null;
		}
		private function mapDialog():Object
		{
			var page:Object=currentPipboyPage();
			if(!page || !("WorldMapHolder_mc" in page) || !("MessageHolder_mc" in page)) return null;
			var holder:DisplayObjectContainer=page.MessageHolder_mc as DisplayObjectContainer;
			if(!holder || !holder.visible || !holder.stage || !holder.numChildren) return null;
			// Bethesda adds the loaded SWF root to MessageHolder, not
			// its inner Menu_mc. Resolve the actual nested message box.
			var box:Object=findMapDialog(holder);
			if(box) {
				var bg:DisplayObject=childNamed(box,"BGRect_mc"),list:DisplayObject=childNamed(box,"List_mc");
				if(bg && list && bg.stage && list.stage) {
					var r:Rectangle=bg.getBounds(stage).union(list.getBounds(stage));r.inflate(8,8);
					if(r.width>0 && r.height>0) return {page:page,box:box,bounds:r};
				}
			}
			return {page:page,box:null,bounds:null};
		}

		private function mapPageActive():Boolean
		{
			var page:Object=currentPipboyPage();
			return page && "WorldMapHolder_mc" in page && "LocalMapHolder_mc" in page;
		}
		private function resetMapTap():void
		{
			mapTapPoint=null;mapTapHolder=null;mapTapTime=0;
		}
		private function cancelMapCenter():void
		{
			mapCenterJob=null;
		}
		private function scheduleMapCenter(holder:Object,selected:Object,mask:DisplayObject,p:Point,now:int):void
		{
			if(!holder || !selected || !mask || !("clip" in selected) || !("arrayIndex" in selected)) return;
			var d:DisplayObject=holder as DisplayObject,clip:DisplayObject=selected.clip as DisplayObject;
			if(!d || !d.parent || !shown(clip) || !clip.parent || !shown(mask) || !(holder.MoveMap is Function)) return;
			var origin:Point=clip.localToGlobal(new Point());
			// Do not center an old highlight if native mouse selection has not refreshed.
			if(Point.distance(origin,p)>48) return;
			var bounds:Rectangle=mask.getBounds(stage);
			var dest:Point=d.parent.globalToLocal(new Point(bounds.x+bounds.width*.5,bounds.y+bounds.height*.5));
			var from:Point=d.parent.globalToLocal(origin);
			var dx:Number=dest.x-from.x,dy:Number=dest.y-from.y;
			if(!isFinite(dx) || !isFinite(dy) || Math.sqrt(dx*dx+dy*dy)<2) return;
			mapCenterJob={holder:holder,mask:mask,clip:clip,index:selected.arrayIndex,
				parent:d.parent,page:currentPipboyPage(),scale:Number(holder.mapScale),
				x:d.x,y:d.y,dx:dx,dy:dy,from:from,due:now+420,start:-1,progress:0};
		}
		private function advanceMapCenter():void
		{
			var j:Object=mapCenterJob;
			if(!j) return;
			try {
				var holder:Object=j.holder,d:DisplayObject=holder as DisplayObject;
				var page:Object=currentPipboyPage(),root:Object=menuRoot();
				if(!stage || mapCount || !page || page!==j.page || !root || !root.DataObj ||
					(int(root.DataObj.CurrentTab)==1?page.LocalMapHolder_mc:page.WorldMapHolder_mc)!==holder ||
					!shown(d) || d.parent!==j.parent || !shown(j.mask as DisplayObject) || holder.disableInput ||
					!holder.mapLoaded || mapDialog() || activeQuantity() ||
					Math.abs(Number(holder.mapScale)-j.scale)>.00001 ||
					Math.abs(d.x-j.x)>.5 || Math.abs(d.y-j.y)>.5) {cancelMapCenter();return;}
				var now:int=getTimer();
				if(now<j.due) return;
				if(j.start<0) {
					var selection:Object=holder.selectedMarkerInfo;
					if(!selection || selection.arrayIndex!=j.index) {cancelMapCenter();return;}
					j.start=now;
				}
				var t:Number=Math.min(1,Math.max(0,(now-j.start)/260));
				var eased:Number=t*t*(3-2*t);
				var step:Number=eased-j.progress;
				if(step<=0) return;
				var oldX:Number=d.x,oldY:Number=d.y;
				holder.MoveMap(j.dx*step,j.dy*step);
				j.x=d.x;j.y=d.y;j.progress=eased;
				// Follow the location rather than letting the stationary mouse
				// accidentally highlight a different marker while the map moves.
				var anchor:Point=j.parent.localToGlobal(new Point(j.from.x+d.x-oldX,j.from.y+d.y-oldY));
				j.from.x+=d.x-oldX;j.from.y+=d.y-oldY;
				if(helper) helper.MoveMouse(anchor.x,anchor.y);
				if(t>=1 || mapCenterJob!==j) cancelMapCenter();
			} catch(e:Error) {cancelMapCenter();log("map: centering canceled: "+e.toString());}
		}
		private function mapTap(p:Point):void
		{
			var now:int=getTimer();
			var twice:Boolean=mapTapPoint && mapTapHolder==mapTarget && now-mapTapTime<=420 && Point.distance(mapTapPoint,p)<=32;
			var oldSelection:Object=mapTarget?mapTarget.selectedMarkerInfo:null;
			var oldIndex:Number=oldSelection?Number(oldSelection.arrayIndex):-1;
			if(!helper || !helper.MoveMouse(p.x,p.y)) {resetMapTap();return;}
			// The native map makes bCanPlaceMarker false over a fast-travel
			// destination because A is shared. A touch double-tap is instead
			// an explicit custom-marker gesture; use the separate native event.
			if(!mapTarget || mapTarget.disableInput || mapDialog() || activeQuantity()) {resetMapTap();return;}
			var selected:Object=mapTarget.selectedMarkerInfo;
			var canMark:Boolean=mapTarget.bCanPlaceMarker ||
				(selected != null && mapTarget.bCanFastTravel &&
				 mapTarget.GetMouseWorldCoords is Function && mapTarget.HasPlayerSetMarker is Function);
			if(twice && canMark) {
				cancelMapCenter();resetMapTap();
				mapTarget.dispatchEvent(new Event("MapHolder:set_custom_marker",true,true));
				log("map: double-tap custom marker (location highlighted="+(selected!=null)+")");
				return;
			}
			// A first tap only selects/highlights the destination. Never open
			// fast travel while a second tap could be intended to place a marker.
			// The native Fast Travel prompt and physical controller remain intact.
			mapTapPoint=p.clone();mapTapHolder=mapTarget;mapTapTime=now;
			if(selected && !twice && Number(selected.arrayIndex)!=oldIndex) scheduleMapCenter(mapTarget,selected,mapMask,p,now);
		}

		private function currentMap(p:Point):Object
		{
			var page:Object=currentPipboyPage(), root:Object=menuRoot();
			if(!page || !root || mapDialog() || activeQuantity() || promptAt(host as DisplayObjectContainer,p) || headerHit(p,false) || !("DataObj" in root) || !root.DataObj || !("WorldMapHolder_mc" in page) || !("LocalMapHolder_mc" in page)) return null;
			var local:Boolean=int(root.DataObj.CurrentTab)==1;
			var holder:Object=local?page.LocalMapHolder_mc:page.WorldMapHolder_mc;
			var mask:DisplayObject=(local?page.LocalMapMask_mc:page.WorldMapMask_mc) as DisplayObject;
			if(!holder || !mask || !holder.mapLoaded || holder.disableInput || !mask.getBounds(stage).contains(p.x,p.y)) return null;
			if(!(holder.MoveMap is Function) || !(holder.ZoomMap is Function)) return null;
			mapMask=mask;
			return holder;
		}

        // Recheck live ownership before every queued frame or marker action.
        // A holder may outlive the active tab, especially with custom SWFs.
        private function mapMotionReady():Boolean {
            var display:DisplayObject=mapTarget as DisplayObject;
            if(!display || !display.stage || display.parent!==mapGestureParent ||
                !shown(display) || !shown(mapMask) || mapTarget.disableInput || !mapTarget.mapLoaded) return false;
            var page:Object=currentPipboyPage(),root:Object=menuRoot();
            return page!=null && page===mapGesturePage && root!=null && root.DataObj!=null &&
                (int(root.DataObj.CurrentTab)==1?page.LocalMapHolder_mc:page.WorldMapHolder_mc)===mapTarget &&
                !mapDialog() && !activeQuantity();
        }
        private function clearMap():void
        {
            mapTarget=null;mapMask=null;mapPoints={};mapCount=mapPeak=0;mapMoved=false;mapBlocked=false;mapPairIntent=mapPairDirection=0;
            mapGesturePage=null;mapGestureParent=null;mapTripleAnchor=null;mapTripleAllowed=false;
            resetMapPinch();
        }

		private function mapCenter():Point
		{
			var p:Point=new Point();
			for each(var f:Object in mapPoints) {p.x+=f.p.x;p.y+=f.p.y;}
			if(mapCount) {p.x/=mapCount;p.y/=mapCount;}
			return p;
		}

		private function mapDistance():Number
		{
			var a:Array=[];
			for each(var f:Object in mapPoints) a.push(f.p);
			return a.length==2?Point.distance(a[0],a[1]):0;
		}

		private function resetMapPinch():void
		{
			mapPinchBefore=null;mapPinchAfter=null;mapPinchDelta=0;
			mapZoomChanged=false;mapSoundGuardFailed=mapSoundRestoreFailed;
		}

		// Preserve the actual engine zoom method (bounds, marker refresh,
		// callbacks). Temporarily gate only its zoom sound, never all UI audio.
		private function quietMapZoom(amount:Number):Boolean
		{
			var now:int=getTimer();
			var code:Object=null,original:Function=null,proxy:Function=null;
			var installed:Boolean=false,active:Boolean=true;
			if(!mapSoundGuardFailed) {
				try {
					code=mapTarget.codeObj;
					original=code?code["PlaySound"] as Function:null;
					if(original) {
						proxy=function(...args):* {
							if(active && args.length && String(args[0])=="UIPipBoyMapZoom") return undefined;
							return original.apply(code,args);
						};
						code["PlaySound"]=proxy;
						installed=code["PlaySound"]===proxy;
					}
				} catch(e:Error) {}
				if(!installed) {
					mapSoundGuardFailed=true;
					log("map: zoom sound guard unavailable; using rate-limited native zoom");
				}
			}
			var applied:Boolean=false;
			try {
				// Custom SWFs may expose a read-only sound function. Preserve
				// native behavior in that case, but coalesce calls to <=5/s.
				if(installed || now-mapLastNativeZoom>=220) {
					mapLastNativeZoom=now;
					var before:Number=Number(mapTarget.mapScale);
					mapTarget.ZoomMap(amount);
					var after:Number=Number(mapTarget.mapScale);
					if(installed && isFinite(before) && isFinite(after) && Math.abs(after-before)>0.00001) mapZoomChanged=true;
					applied=true;
				}
			} finally {
				active=false;
				// Do not overwrite another handler if the game/mod replaced it.
				// Even if restoration fails, the inactive proxy passes all sounds.
				if(code && proxy && original) {
					try {
						if(code["PlaySound"]===proxy) {
							code["PlaySound"]=original;
							if(code["PlaySound"]===proxy) mapSoundRestoreFailed=mapSoundGuardFailed=true;
						}
					} catch(restore:Error) {mapSoundRestoreFailed=mapSoundGuardFailed=true;}
				}
			}
			return applied;
		}

        // Use the same anchor pipeline for one-finger pan and two-finger zoom.
        // Aggregate absolute endpoints so sample interleaving cannot add drift.
        private function queueMapPan(before:Point,after:Point):void {
            if(!mapPinchBefore) mapPinchBefore=before.clone();
            mapPinchAfter=after.clone();
        }
		private function queueMapPinch(before:Point,after:Point,dist:Number,nextDist:Number):void
		{
            queueMapPan(before,after);
			if(dist>5 && nextDist>5) {
				var amount:Number=Math.log(nextDist/dist)*0.5;
				if(isFinite(amount)) mapPinchDelta=Math.max(-0.25,Math.min(0.25,mapPinchDelta+amount));
			}
		}

		// One combined zoom per movie frame, not one zoom per contact message.
		// Re-anchor the same map point under the moving pinch centre.
		private function flushMapPinch():void
		{
			if(!mapPinchBefore || !mapPinchAfter) return;
            var single:Boolean=mapCount==1 && mapPeak==1;
            var pair:Boolean=mapCount==2 && mapPeak==2 && mapPairIntent==1;
			if((!single&&!pair) || mapBlocked || !mapMotionReady()) {
                mapPinchBefore=null;mapPinchAfter=null;mapPinchDelta=0;
                if(!single&&!pair) return;
                mapBlocked=true;return;
			}
			try {
				var display:DisplayObject=mapTarget as DisplayObject;
				if(!display || !display.stage || !display.parent || !display.visible) {resetMapPinch();return;}
				var parentDisplay:DisplayObject=display.parent;
				var anchor:Point=display.globalToLocal(mapPinchBefore);
				var destination:Point=parentDisplay.globalToLocal(mapPinchAfter);
				var amount:Number=pair?Math.max(-0.15,Math.min(0.15,mapPinchDelta)):0;
				if(Math.abs(amount)>=0.001) {
					var level:Number=Number(mapTarget.mapScale);
					if(isFinite(level) && ((level<=0 && amount<0)||(level>=1 && amount>0))) mapPinchDelta=0;
					else if(quietMapZoom(amount)) {
                        mapPinchDelta-=amount;
                        var actual:Number=Number(mapTarget.mapScale);
                        // At a native clamp, discard unapplied outward motion.
                        if(isFinite(actual) && isFinite(level) && Math.abs(actual-level)<.000001) mapPinchDelta=0;
                    }
				}
				var moved:Point=parentDisplay.globalToLocal(display.localToGlobal(anchor));
				var dx:Number=destination.x-moved.x,dy:Number=destination.y-moved.y;
				if(Math.abs(dx)>0.01 || Math.abs(dy)>0.01) mapTarget.MoveMap(dx,dy);
				// Keep a pending amount only when throttled or capped. Panning
				// is applied now, so the next zoom anchors at the latest centre.
				if(Math.abs(mapPinchDelta)>=0.001) mapPinchBefore=mapPinchAfter.clone();
				else {mapPinchBefore=null;mapPinchAfter=null;}
			} catch(e:Error) {
				log("map: pinch update failed "+e);
				resetMapPinch();mapBlocked=true;
			}
		}

		private var mapPairIntent:int=0; // 0 undecided, 1 pinch, 2 parallel swipe
		private var mapPairDirection:int=0;
		private function mapPairSwipe():int
		{
			var a:Array=[];
			for each(var f:Object in mapPoints) a.push(f.raw.subtract(f.rawStart));
			if(a.length!=2) return 0;
			var x:Number=(a[0].x+a[1].x)*.5,y:Number=(a[0].y+a[1].y)*.5;
			var ax:Number=Math.abs(a[0].x),bx:Number=Math.abs(a[1].x),m:Number=Math.max(ax,bx);
			if(a[0].x*a[1].x<=0 || ax<26 || bx<26 || Math.abs(x)<1.35*Math.abs(y) ||
				Math.abs(a[0].x-a[1].x)>Math.max(24,.5*m) || Math.abs(a[0].y-a[1].y)>Math.max(48,.85*m)) return 0;
			return x<0?1:-1;
		}
		private function mapPinchIntent():Boolean
		{
			var a:Array=[];
			for each(var f:Object in mapPoints) a.push(f);
			if(a.length!=2) return false;
			var d0:Point=a[0].raw.subtract(a[0].rawStart),d1:Point=a[1].raw.subtract(a[1].rawStart);
			var span:Number=Math.abs(Point.distance(a[0].raw,a[1].raw)-Point.distance(a[0].rawStart,a[1].rawStart));
			var center:Number=Point.distance(new Point(),new Point((d0.x+d1.x)*.5,(d0.y+d1.y)*.5));
			return span>=18 && (span>center*1.8 || d0.x*d1.x+d0.y*d1.y<0);
		}
		private function mapContact(kind:String,p:Point,id:String,raw:Point):Boolean
		{
			if(kind=="contactDown") {
				cancelMapCenter();
				if(!mapCount) {
					mapTarget=currentMap(p);
					if(!mapTarget) {mapMask=null;return false;}
                    mapGesturePage=currentPipboyPage();
                    mapGestureParent=(mapTarget as DisplayObject).parent;
                    mapTripleAnchor=null;mapTripleAllowed=true;
					releaseGesture();
					mapStart=getTimer();mapMoved=false;mapPeak=0;mapBlocked=false;mapPairIntent=0;mapPairDirection=0;
					if(mapTapHolder!=mapTarget || getTimer()-mapTapTime>420) resetMapTap();
					velocity=0;target=null;targetObj=null;swallowClick=false;
				}
				if(mapPoints[id]) return true;
                // Finish any one-finger movement before changing the pair baseline.
                if(mapCount==1 && mapPeak==1) flushMapPinch();
				if(!mapMask || !mapMask.getBounds(stage).contains(p.x,p.y)) {resetMapTap();mapBlocked=true;}
				mapPoints[id]={p:p,start:p.clone(),raw:raw,rawStart:raw.clone(),tapStart:raw.clone()};++mapCount;
				if(mapCount>=2) {
					resetMapTap();
					var changed:Boolean=mapZoomChanged;
					resetMapPinch();mapZoomChanged=changed;
					// Fresh two-finger baseline; never inherit a previous separation.
					for each(var contact:Object in mapPoints) {contact.start=contact.p.clone();contact.rawStart=contact.raw.clone();}
				}
				mapPeak=Math.max(mapPeak,mapCount);
                if(mapCount==3) {
                    mapTripleAllowed=mapTripleAllowed && !mapBlocked && !mapMoved &&
                        mapPairIntent==0 && getTimer()-mapStart<=250;
                    mapTripleAnchor=mapTripleAllowed?mapCenter():null;
                    // A three-finger chord is a marker gesture, never a pan or page swipe.
                    mapPairIntent=0;mapPairDirection=0;
                } else if(mapCount>3) {
                    mapTripleAllowed=false;mapTripleAnchor=null;mapBlocked=true;
                }
				return true;
			}
			if(!mapCount || !mapPoints[id]) return false;
			if(!mapMotionReady()) mapBlocked=true;
			var before:Point=mapCenter();
			var dist:Number=mapDistance();
			var f:Object=mapPoints[id];
            var wasMoved:Boolean=mapMoved;
            if(Point.distance(f.tapStart,raw)>18) mapTripleAllowed=false;
			if(Point.distance(f.start,p)>12) {mapMoved=true;resetMapTap();}
			f.p=p;f.raw=raw;
			var after:Point=mapCenter();
			if(mapCount==2 && mapPeak==2 && !mapBlocked && !mapPairIntent) {
				var swipe:int=mapPairSwipe();
				if(swipe) {mapPairIntent=2;mapPairDirection=swipe;mapTripleAllowed=false;resetMapPinch();}
				else if(mapPinchIntent()) {
                    mapPairIntent=1;mapTripleAllowed=false;
                    // Include displacement accumulated before intent was recognized.
                    var pair:Array=[];
                    for each(var member:Object in mapPoints) pair.push(member.start);
                    if(pair.length==2) {
                        before=new Point((pair[0].x+pair[1].x)*.5,(pair[0].y+pair[1].y)*.5);
                        dist=Point.distance(pair[0],pair[1]);
                    }
                }
			}
            if((kind=="contactMove"||kind=="contactUp") && !mapBlocked && mapPeak<3 && (mapMoved || mapCount==2)) {
                if(mapCount==2 && mapPairIntent==1) queueMapPinch(before,after,dist,mapDistance());
                else if(mapCount==1 && mapPeak==1) queueMapPan(wasMoved?before:f.start,after);
            }
			if(kind=="contactUp") {
                // Consume the final sample before deleting its contact.
                if(mapPeak<=2) flushMapPinch();
				// Retain the sound flag until the last finger lifts.
				mapPinchBefore=null;mapPinchAfter=null;mapPinchDelta=0;
				delete mapPoints[id];--mapCount;
				if(!mapCount) {
                    if(mapPeak==3 && mapTripleAllowed && mapTripleAnchor && !mapBlocked &&
                        !mapMoved && getTimer()-mapStart<=450 && mapMotionReady() &&
                        mapMask.getBounds(stage).contains(mapTripleAnchor.x,mapTripleAnchor.y)) {
                        // Same original marker dispatch as double-tap; no fast-travel input.
                        var marker:Point=mapTripleAnchor;
                        if(helper && helper.MoveMouse(marker.x,marker.y) && mapMotionReady()) {
                            var markSelected:Object=mapTarget.selectedMarkerInfo;
                            if(mapTarget.bCanPlaceMarker || (markSelected!=null && mapTarget.bCanFastTravel &&
                                mapTarget.GetMouseWorldCoords is Function && mapTarget.HasPlayerSetMarker is Function)) {
                                mapTarget.dispatchEvent(new Event("MapHolder:set_custom_marker",true,true));
                                log("map: three-finger custom marker");
                            }
                        }
                        resetMapTap();clearMap();return true;
                    }
					if(mapPeak==2 && mapPairIntent==2 && !mapBlocked && mapPairDirection && !confirmationState()) {
						var direction:int=mapPairDirection;
						resetMapTap();clearMap();
						if(changeTab(direction,true)) log("map: parallel two-finger page swipe "+direction);
						return true;
					}
					if(mapPeak==2 && mapZoomChanged && !mapBlocked && mapTarget && !mapTarget.disableInput) {
						try {
                            // ZoomMap already performed native refresh while moving.
                            // Avoid a second zero-step native zoom (and possible second sound).
							var soundObj:Object=mapTarget.codeObj;
							if(soundObj && soundObj.PlaySound is Function) {soundObj.PlaySound("UIPipBoyMapZoom");log("map: pinch release sound");}
						} catch(soundError:Error) {log("map: release sound unavailable");}
					}
					if(mapPeak==1 && !mapMoved && !mapBlocked && getTimer()-mapStart<=350) mapTap(p);
					else resetMapTap();
					clearMap();
				}
			}
			return true;
		}

		// ---- native entry point --------------------------------------------------------------------

		public function onTouch(a_kind:String, a_x:Number, a_y:Number, a_dx:Number, a_dy:Number,
			a_vx:Number, a_vy:Number, a_clientW:Number, a_clientH:Number):Boolean
		{
			try {
				if(disposed) return false;
				if(a_kind=="cancel" || a_kind=="suspend" || a_kind=="navCancel") {
                    resetSession(a_kind=="suspend",a_kind=="navCancel");return true;
                }
				if(!stage) return false;
                // Never leave touch on a dimmed incoming page.
                if(a_kind=="begin" || a_kind=="contactDown") finishInventoryArrival();
				var p:Point = toStage(a_x, a_y, a_clientW, a_clientH);
				if(a_kind.indexOf("contact")==0) {
					if(a_kind=="contactDown" && mapCount==0 && a_dy!=1) return false;
					if(a_kind=="contactDown") drawProbe(p);
					return mapContact(a_kind,p,String(uint(a_dx)),new Point(a_vx,a_vy));
				}
				if(a_kind=="slideCancel") {if(slide) slide.cancel();return true;}
                if(a_kind=="slideTouchDown") {if(slide) slide.touchDown();return true;}
				if(a_kind=="slideTrack") {
                    if(!slide || !navAllowed() || confirmationState()) return false;
                    var trackRoot:Object=menuRoot();
                    var trackPage:DisplayObjectContainer=currentPipboyPage();
                    if(Math.abs(a_dx)<.0001) return slide.neutral(trackRoot,trackPage,a_dy!=0);
                    if(a_dy!=0 && nativeMainBoundary(trackRoot,a_dx<0?1:-1)) {
                        slide.neutral(trackRoot,trackPage,true);return false;
                    }
                    if(a_dy==0 && pipboyTabsCompatibility) {
                        var trackRoute:Object=subRoute(trackRoot,trackPage,a_dx<0?1:-1);
                        // Do not translate/clip a mod-owned shared page.
                        if(!trackRoute.exact) {slide.neutral(trackRoot,trackPage,false);return false;}
                    }
                    return slide.track(trackRoot,trackPage,a_dy!=0,a_dx);
                }
				if(a_kind=="slideFinish") {
					var stillTracking:Boolean=slide!=null && slide.finishAllowed(menuRoot(),currentPipboyPage(),a_dy!=0);
					if(a_dx!=0 && !confirmationState() && navAllowed())
                        return changeTab(int(a_dx),a_dy!=0);
					if(slide) {
                        if(stillTracking && !confirmationState() && navAllowed()) slide.releaseBack();
                        else slide.cancel();
                    }
                    return false;
                }
                if(a_kind=="slideReturn") {if(slide) slide.releaseBack();return true;}
                if(a_kind=="mapCenterCancel") {cancelMapCenter();return true;}
				if(a_kind=="mapPageActive") return mapPageActive();
				if(a_kind=="navCanStart") return navCanStart(p) && !confirmationState();
				if(a_kind=="navGlobalAllowed") return navAllowed() && !confirmationState();
				if(a_kind=="subSwipe") return !confirmationState() && changeTab(int(a_dx),false);
				if(a_kind=="mainSwipe") return !confirmationState() && changeTab(int(a_dx),true);
				if(a_kind=="inspectBackAllowed" || a_kind=="inspectBack") {
					var inspectRoot:Object=examineRoot(menuRoot() as DisplayObjectContainer);
					if(!inspectRoot || !isInspect(inspectRoot) || confirmationState() ||
						("enteringText" in inspectRoot && inspectRoot.enteringText) ||
						!(inspectRoot.ProcessUserEvent is Function)) return false;
					if(a_kind=="inspectBackAllowed") return true;
					return Boolean(inspectRoot.ProcessUserEvent("Cancel",false));
				}
				if(a_kind=="previewInspectActive" || a_kind=="previewInspectHit") {
                    var pr:Object=examineRoot(menuRoot() as DisplayObjectContainer);
                    if(!isInspect(pr) || confirmationState() || ("enteringText" in pr && pr.enteringText)) return false;
                    return a_kind=="previewInspectActive" || examineHit(p);
                }
                if(a_kind=="inventorySlideActive") return inventoryPage() && !confirmationState();
                if(a_kind=="previewCraftActive") {
                    var craft:Object=examineRoot(menuRoot() as DisplayObjectContainer);
                    return craft!=null && !isInspect(craft) && !confirmationState() &&
                        !("enteringText" in craft && craft.enteringText) &&
                        craft.AllowRotate is Function && craft.AllowRotate();
                }
                if(a_kind=="previewHit") return examineHit(p);
				if(a_kind=="inventoryPreviewEnd") {nativePreviewSelection=null;return true;}
				if(a_kind=="inventoryPreviewBegin") {
					nativePreviewSelection=null;
					if(!inventoryHit(p) || confirmationState()) return false;
					nativePreviewSelection=inventorySelection();
					return nativePreviewSelection!=null;
				}
				if(a_kind=="inventoryPreviewPage") return sameInventorySelection();
				if(a_kind=="inventoryInspectTap") {
					if(!sameInventorySelection() || !inventoryHit(p)) return false;
					var inspectOwner:Object=currentPipboyPage();
					nativePreviewSelection=null;
					return requestInspect(inspectOwner,inspectHint(host as DisplayObjectContainer));
				}
				if(a_kind=="previewRotateStart" || a_kind=="previewRotateStop") {
					var examine:Object=examineRoot(menuRoot() as DisplayObjectContainer);
					var rotateFn:String=a_kind=="previewRotateStart"?"StartRotate3DItem":"EndRotate3DItem";
					if(examine && examine.BGSCodeObj && examine.BGSCodeObj[rotateFn] is Function) {
						examine.BGSCodeObj[rotateFn]();return true;
					}
					return false;
				}
				if(a_kind=="previewZoomIn" || a_kind=="previewZoomOut") {
					var obj:Object=examineRoot(menuRoot() as DisplayObjectContainer);
					var fn:String=a_kind=="previewZoomIn"?"ZoomIn":"ZoomOut";
					if(isInspect(obj) && obj.BGSCodeObj && obj.BGSCodeObj[fn] is Function) {obj.BGSCodeObj[fn]();return true;}
					return false;
				}
				if(a_kind=="begin") {
                    if(statRoute) {statRoute=null;clearNavigationLease();}
                    if(slide && slide.active) slide.touchDown();
					cancelMapCenter();
					// Finish previous gesture before starting another; retain
					// the velocity flag until existing fling-stop logic sees it.
					releaseGesture(true);
					drawProbe(p);
					if(controllerStyle) {
						confirmationCaptured=true;confirmationAtDown=confirmationState();
						confirmationChoice=confirmationEntry(confirmationAtDown,p);
						if(confirmationAtDown && (confirmationAtDown.kind=="blocked" || confirmationAtDown.kind=="native")) {releaseScroll();return true;}
					}
				}
				if(a_kind=="end") {releasePending=true;releasedAt=getTimer();}
				if(controllerStyle && a_kind!="begin" && confirmationCaptured &&
					(confirmationInvalidated || !sameConfirmation(confirmationAtDown,confirmationState()) ||
					(confirmationAtDown && (confirmationAtDown.kind=="blocked" || confirmationAtDown.kind=="native")))) {
					if(!sameConfirmation(confirmationAtDown,confirmationState())) confirmationInvalidated=true;
					releaseScroll();if(a_kind=="dragStart" || a_kind=="drag" || a_kind=="longPress") swallowClick=true;return true;
				}
				if(controllerStyle) {
					if(a_kind=="begin") {
						var main:Object=mainRoot(),fav:Object=favoritesRoot();
						if(main || fav) {menuBegin(main?main:fav,p,!main);return true;}
						promptAtDown=promptIdentity(p);
						perkGesture=null;
						var perk:Object=perkRoot(menuRoot() as DisplayObjectContainer);
						if(perk) {perkBegin(perk,p);return true;}
					} else if(menuGesture) {
						if(a_kind=="drag") menuMove(p);
						else if(a_kind=="dragStart" || a_kind=="longPress") {menuGesture.dragged=true;swallowClick=true;}
						else if(a_kind=="end") {
                            if(menuGesture.dragged) menuMove(p);
                            flushScroll();menuGesture.ended=true;releaseScroll();
                        }
						return true;
					} else if(perkGesture) {
						if(a_kind=="drag") perkMove(p);
						else if(a_kind=="dragStart") {perkGesture.dragged=true;swallowClick=true;}
						else if(a_kind=="end") perkEnd(p);
						else if(a_kind=="longPress") {perkGesture=null;swallowClick=true;}
						return true;
					}
				}
				switch (a_kind) {
					case "begin":
						var wasFlinging:Boolean = velocity != 0;
						clearPromptCapture();
						velocity = 0;pendingScroll=0;flingRemaining=0;tradeAtDown=null;headerButton=null;
						target=null;targetObj=null;targetKind=0;
						swallowClick = wasFlinging;  // a touch that stops momentum is not a click
						quantityGesture=activeQuantity();
						noteQuantity(quantityGesture);
						quantityDrag=null;quantityPending=null;
						quantitySliderCaptured=false;
						headerKind=quantityGesture?0:headerHit(p,false,true);
						navStart=null;navPage=null;navAxis=0;navDX=navDY=0;navStartMs=getTimer();navCommitted=false;
						resetNavRepeat();barterSwipe=null;resetMapTap();
						bookStart=null;bookOutside=false;newAtDown=null;
						mapDialogAtDown=mapDialog();mapDialogOutside=false;
						if(mapDialogAtDown) {
							log("map: modal captured, nested box="+(mapDialogAtDown.box!=null));
							mapDialogOutside=mapDialogAtDown.bounds!=null && !mapDialogAtDown.bounds.contains(p.x,p.y);
							swallowClick=false;return true;
						}
						if(quantityGesture) {
							swallowClick=false;
							if(quantityAt(quantityGesture,p)) {quantityDrag=quantityGesture;quantitySliderCaptured=true;}
							return true;
						}
						// Quantity dialogs already own the preview above. A pending valid
						// trade owns the same box before the ordinary Inspect action.
						tradeAtDown=tradeHit(p);
						if(tradeAtDown) {log("trade: captured "+tradeAtDown.kind+" "+tradeAtDown.bounds);return true;}
						previewInspectAtDown=previewInspect(p);
						if(previewInspectAtDown) {log("preview: tap candidate captured");return true;}
                        // Main header and named STAT controls own the contact
                        // before optional NEW/custom header scans.
                        if(!headerKind) {
                            statAtDown=statShortcut(p);
                            if(statAtDown) {log("STAT: captured "+statAtDown.kind);return true;}
                        }
						// Explicit controls win before a general navigation gesture.
						newAtDown=headerAtDown?null:newTabAt(p);
						if(newAtDown) return true;
						if(!headerAtDown) {customPipTabAtDown=customPipTab(p);if(customPipTabAtDown) return true;}
						if(capturePrompt(p)) return true;
						bookStart=bookRoot();
						if(bookStart) {
							var paper:Rectangle=bookBounds(bookStart);
							bookOutside=paper!=null && !paper.contains(p.x,p.y);
							navStart=p.clone();return true;
						}
						if(navCanStart(p)) {navStart=p.clone();navPage=currentPipboyPage();}
						if(headerKind) return true;
						headerButton=hitHeader(menuRoot(),p);
						if(headerButton) return true;
                        barterSwipe=barterInventory(p);
                        if(barterSwipe) {
                            inventoryFocusChanged=stage.focus!==barterSwipe.list;
                            var focused:Boolean=focusInventory(barterSwipe);
                            listTapScope={kind:"inventory",root:menuRoot(),owner:barterSwipe.owner,
                                side:barterSwipe.side,list:barterSwipe.list};
                            if(focused) {
                                var row:Object=listEntryHit(barterSwipe.list,p);
                                if(row) listAtDown={list:row.list,index:row.index,data:row.list.entryList[row.index]};
                                pick(p,barterSwipe.list as DisplayObjectContainer);
                            } else releaseScroll();
                        } else {
                            pick(p);
                            var terminal:Object=terminalRoot();
                            if(terminal) {
                                listTapScope={kind:"terminal",root:terminal};
                                var terminalRow:Object=entryAt(terminal as DisplayObjectContainer,p,0);
                                if(terminalRow) listAtDown={list:terminalRow.list,index:terminalRow.index,data:terminalRow.list.entryList[terminalRow.index]};
                            }
                        }
						if(barterSwipe) navStart=p.clone();
						log("begin at stage (" + int(p.x) + ", " + int(p.y) + "), mouse (" + int(stage.mouseX) + ", "
							+ int(stage.mouseY) + "), " + candidates + " scrollable(s), target " + describe());
						break;
					case "dragStart":
						swallowClick = true;
						break;
					case "drag":
						if(mapDialogAtDown) break;
						if(quantityDrag) {quantityPending=p.clone();break;}
						if(quantityGesture || headerButton || tradeAtDown || newAtDown || customPipTabAtDown || previewInspectAtDown || statAtDown) break;
						if(promptCapture) {
							if(promptStick.length && promptCapture.ButtonVisible && helper && "DrivePrompt" in helper) {
								helper.DrivePrompt(promptStick,(p.x-promptOrigin.x)/promptRadius,(promptOrigin.y-p.y)/promptRadius);
							}
							break;
						}
						if(navCommitted) {repeatNavigation(p,a_dx);break;}
						if(navStart) {
							// Lock one axis per gesture. Buffer the initial vertical delta
							// until intent is clear, so a horizontal swipe cannot scroll a list.
							navDX+=a_dx;navDY+=a_dy;
							if(navAxis==0) {
								var ax:Number=Math.abs(navDX),ay:Number=Math.abs(navDY);
								if(Math.sqrt(ax*ax+ay*ay)>=12) {
									if(ax>=1.4*ay) navAxis=1;
									else if(ay>=1.2*ax || Math.sqrt(ax*ax+ay*ay)>=30) {
										navAxis=2;
										if(target && !headerKind && !bookStart) pendingScroll+=-navDY/scale;
									}
								}
							} else if(navAxis==2 && target && !headerKind && !bookStart) pendingScroll+=-a_dy/scale;
							// Commit an unambiguous Pip-Boy swipe as soon as it crosses
							// the threshold; one navigation per contact. Books stay release-driven.
							if(!bookStart && barterSwipe && navAxis==1 &&
								Math.abs(navDX)>=Math.max(24,stage.stageWidth*.030) && Math.abs(navDX)>=1.35*Math.abs(navDY)) {
								navCommitted=barterSwipe?barterStep(navDX<0?1:-1,p):changeTab(navDX<0?1:-1,false);
								if(navCommitted) {velocity=0;pendingScroll=0;swallowClick=true;if(!barterSwipe) beginNavRepeat(p);log("navigation: committed during drag");}
							}
							break;
						}
						if(!headerKind && target) pendingScroll += -a_dy / scale;
						break;
					case "end":
						if(mapDialogAtDown) break;
						if(navCommitted) {pendingScroll=0;velocity=0;resetNavRepeat();barterSwipe=null;break;}
						if(promptCapture) {clearPromptCapture();break;}
						if(quantityDrag) {quantityPending=null;quantityAt(quantityDrag,p,true);quantityDrag=null;break;}
						if(quantityGesture || activeQuantity()) {pendingScroll=0;break;}
						if(headerButton || tradeAtDown || newAtDown || statAtDown || customPipTabAtDown || previewInspectAtDown) break;
						if(navStart) {
							var elapsed:int=getTimer()-navStartMs;
							// Mobile-style swipe: either deliberate distance or a short fast flick.
							var dist:Number=Math.abs(navDX);
							var horizontal:Boolean=navAxis==1 && dist>=1.5*Math.abs(navDY) &&
								(dist>=Math.max(30,stage.stageWidth*.040) || (dist>=30 && elapsed<=350 && Math.abs(a_vx)>250));
							if(horizontal) {
								velocity=0;pendingScroll=0;swallowClick=true;
								if(bookStart && bookRoot()==bookStart) bookSwipe(navDX<0?1:-1);
								else if(barterSwipe) barterStep(navDX<0?1:-1,p);
								// Native raw recognizer owns Pip-Boy subtab navigation.
								break;
							}
							if(bookStart || headerKind || navAxis!=2) {pendingScroll=0;break;}
						}
						if(headerKind) break;
						flushScroll();
						if (Math.abs(a_vy / scale) >= MIN_FLING && target && isFinite(a_vy)) {
							velocity = Math.max(-650,Math.min(650,-a_vy / scale));
							lastFrame = getTimer();flingUntil=lastFrame+180;flingRemaining=Math.min(48,rowPx*2);
						}
						break;
					default:
						break;
				}
				return true;
			} catch (e:Error) {
				log("onTouch(" + a_kind + ") failed: " + e.toString());
				resetSession();
			}
			return false;
		}

		// Controller-style tap: select the list entry under the finger.
		//   returns 0  nothing selectable here (the plugin then clicks the spot inside Flash: words, buttons)
		//           1  an entry was selected
		//           2  the entry was already selected (the plugin then presses A to activate it)
		public function tapAt(a_x:Number, a_y:Number, a_clientW:Number, a_clientH:Number):int
		{
			try {
				var p:Point = toStage(a_x, a_y, a_clientW, a_clientH);
				// Modal, header and button prompts outrank item lists.
				if(controllerStyle) {
					var currentConfirmation:Object=confirmationState();
					if(!confirmationCaptured || confirmationInvalidated || !sameConfirmation(confirmationAtDown,currentConfirmation)) {log("tap: modal context invalidated");return 3;}
					if(currentConfirmation && currentConfirmation.kind=="blocked") {log("tap: blocked by "+(currentConfirmation.panel?currentConfirmation.panel.name:"modal state"));return 3;}
					if(currentConfirmation && currentConfirmation.kind=="native") {
						var choiceNow:Object=confirmationEntry(currentConfirmation,p);
						if(!swallowClick && choiceNow && confirmationChoice && choiceNow.list===confirmationChoice.list &&
							choiceNow.index==confirmationChoice.index && choiceNow.data===confirmationChoice.data &&
							!choiceNow.list.disableInput && !choiceNow.list.disableSelection && choiceNow.list.onEntryPress is Function) {
							choiceNow.list.selectedIndex=choiceNow.index;
							if(int(choiceNow.list.selectedIndex)==choiceNow.index) choiceNow.list.onEntryPress(new MouseEvent(MouseEvent.CLICK));
						}
						return 3;
					}
				}
				if(swallowClick) { swallowClick=false;perkGesture=null;return 3; }
				var mainMenu:Object=controllerStyle?mainRoot():null,favMenu:Object=controllerStyle?favoritesRoot():null;
				if(mainMenu || favMenu) return menuTap(mainMenu?mainMenu:favMenu,p);
				var levelMenu:Object=controllerStyle?perkRoot(menuRoot() as DisplayObjectContainer):null;
				if(levelMenu) return perkTap(levelMenu,p);
				var quantity:Object=activeQuantity();
				noteQuantity(quantity);
				if(quantity) {
					// A touch beginning before this modal opened cannot commit it.
					if(quantityGesture==quantity && !quantitySliderCaptured) quantityTap(quantity,p);
					quantityGesture=null;
					return 3;
				}
				if(quantityGesture) {quantityGesture=null;return 3;}
				var root:Object=menuRoot();
				var dialog:Object=mapDialog();
				if(dialog || mapDialogAtDown) {
					var startedDialog:Object=mapDialogAtDown;
					mapDialogAtDown=null;
					if(dialog && startedDialog && dialog.box && dialog.box==startedDialog.box) {
						if(mapDialogOutside && dialog.bounds && !dialog.bounds.contains(p.x,p.y)) {
							// Invoke the map page's own Cancel path, not Yes/No by index.
							if(dialog.page.ProcessUserEvent is Function) {
								dialog.page.ProcessUserEvent("Cancel",false);
								log("map: outside dialog tap -> cancel");
							}
						} else if(!mapDialogOutside && dialog.bounds && dialog.bounds.contains(p.x,p.y)) {
							var choice:Object=entryAt(dialog.box as DisplayObjectContainer,p,0);
							if(choice && choice.list===dialog.box.List_mc && choice.index>=0 &&
								dialog.box.buttonArray && choice.index<dialog.box.buttonArray.length) {
								choice.list.selectedIndex=choice.index;
								if(int(choice.list.selectedIndex)==choice.index) {
									// Native map page listens to the message box's bubbling ITEM_PRESS.
									// Dispatch from the actual list (one event, no duplicate fallback).
									choice.list.dispatchEvent(new Event("BSScrollingList::itemPress",true,true));
									log("map: dialog choice "+choice.index);
								}
							}
							mapDialogOutside=false;return 3;
						}
					}
					mapDialogOutside=false;return 3;
				}
				if(previewInspectAtDown) {
					var previewNow:Object=previewInspect(p);
					if(previewNow && previewNow.hint===previewInspectAtDown.hint && previewNow.owner===previewInspectAtDown.owner && previewNow.list===previewInspectAtDown.list &&
						previewNow.entry===previewInspectAtDown.entry) {
						log(requestInspect(previewNow.owner,previewNow.hint)?"preview: inspect requested":"preview: native inspect rejected");
					}
					return 3;
				}
				if(bookStart) {
					var book:Object=bookRoot(),outside:Boolean=bookOutside;
					bookStart=null;bookOutside=false;
					if(book) {
						var bookPrompt:Object=promptAt(host as DisplayObjectContainer,p);
						if(bookPrompt) return invokePrompt(bookPrompt,p);
						var paper:Rectangle=bookBounds(book);
						if(outside && paper && !paper.contains(p.x,p.y) && helper && helper.PressPrompt("B")) log("book: outside tap -> put away");
					}
					return 3;
				}
                if(statAtDown) {
                    var oldStat:Object=statAtDown,nowStat:Object=statShortcut(p);
                    statAtDown=null;
                    if(nowStat && nowStat.obj===oldStat.obj && nowStat.root===oldStat.root &&
                        nowStat.page===oldStat.page && nowStat.tab==oldStat.tab && nowStat.kind==oldStat.kind)
                        activateStat(nowStat);
                    return 3;
                }
				if(newAtDown) {
					var newHit:Object=newTabAt(p),oldNew:Object=newAtDown;newAtDown=null;
					if(newHit && newHit.label===oldNew.label && newHit.obj===oldNew.obj &&
                        newHit.event==oldNew.event && newHit.index==oldNew.index) activateNew(newHit,p);
					return 3;
				}
				if(customPipTabAtDown) {
					var customNow:Object=customPipTab(p);
					if(customNow && customNow.obj===customPipTabAtDown.obj && customNow.event==customPipTabAtDown.event) activateHeader(customNow,p);
					return 3;
				}
				if(!quantity && headerHit(p,true)) return 3;
				if(controllerStyle && headerKind) return 3;
				if(headerButton) {
					var currentHeader:Object=hitHeader(root,p);
					if(currentHeader && currentHeader.obj==headerButton.obj) activateHeader(currentHeader,p);
					headerButton=null;return 3;
				}
				if(tradeAtDown) {
					var counter:Object=tradeHit(p);
					var started:Object=tradeAtDown;tradeAtDown=null;
					if(counter && counter.kind==started.kind && counter.box==started.box && counter.owner==started.owner && validTrade(counter.owner)) {
						log("trade: "+counter.kind+" tap -> native accept trade");
						counter.owner.onAcceptTrade();
					} else log("trade: tap rejected (moved, hidden or invalid)");
					return 3;
				}
				var prompt:Object=promptAt(host as DisplayObjectContainer,p);
				if(prompt) {
					if(controllerStyle && !samePrompt(promptAtDown,promptIdentity(p))) return 3;
					return invokePrompt(prompt,p);
				}
				if(promptAtDown) return 3;
				// Resolve inactive vendor rows only after native focus transfer.
				var inv:Object=barterInventory(p);
                if(inv) {
                    // A release over a different side must not transfer an item.
                    if(controllerStyle && (!listTapScope || listTapScope.kind!="inventory" ||
                        listTapScope.root!==root || listTapScope.owner!==inv.owner ||
                        listTapScope.side!==inv.side || listTapScope.list!==inv.list)) return 3;
                    inventoryFocusChanged=inventoryFocusChanged || stage.focus!==inv.list;
                    if(!focusInventory(inv)) return 3;
                } else if(listTapScope && listTapScope.kind=="inventory") return 3;
				// every list counts here, also one too short to scroll
				var hit:Object = null;
				var page:DisplayObjectContainer = currentPipboyPage();
				if (page) {
					hit = entryAt(page, p, 0);
				}
				if (!page && root is DisplayObjectContainer) {
					hit = entryAt(DisplayObjectContainer(root), p, 0);
				}
                if(inv) hit=listEntryHit(inv.list,p);
                if(listTapScope && listTapScope.kind=="terminal") {
                    if(terminalRoot()!==listTapScope.root) return 3;
                    hit=entryAt(listTapScope.root as DisplayObjectContainer,p,0);
                }
                if(listTapScope && (hit || listAtDown || listTapScope.kind=="inventory")) {
                    if(!hit || !listAtDown || hit.list!==listAtDown.list || hit.index!=listAtDown.index ||
                        !hit.list.entryList || hit.list.entryList[hit.index]!==listAtDown.data ||
                        hit.list.disableInput || hit.list.disableSelection) return 3;
                }
				if (!hit) {
					log("tap at stage (" + int(p.x) + ", " + int(p.y) + "): no list entry");
					return 0;
				}
				var list:Object = hit.list;
				var where:String = hit.list.name + " (" + getQualifiedClassName(hit.list) + ")";
				var wasSelected:Boolean=!inventoryFocusChanged && int(list.selectedIndex)==hit.index && stage.focus==list;
				if(list is flash.display.InteractiveObject) stage.focus=list as flash.display.InteractiveObject;
				list.selectedIndex = hit.index;
                // A terminal's own visible list entry handler is the native
                // activation path. Freeform hacking words keep existing hit routing.
                if(controllerStyle && listTapScope && listTapScope.kind=="terminal" && listAtDown) {
                    if(int(list.selectedIndex)==hit.index && list.entryList[hit.index]===listAtDown.data &&
                        !list.disableInput && !list.disableSelection && list.onEntryPress is Function) {
                        list.onEntryPress(new MouseEvent(MouseEvent.CLICK));
                        log("terminal: native list activation "+hit.index);
                        return 3;
                    }
                    return 1;
                }
				// Radio tuning is a single-tap action, not the generic two-tap inventory flow.
				// The native radio page listens to ITEM_PRESS to toggle its selected station.
				if(controllerStyle && page && getQualifiedClassName(page).indexOf("Pipboy_RadioPage")>=0 &&
					"List_mc" in page && Object(page).List_mc===list) {
					var station:Object=list.selectedEntry;
					if(!list.disableInput && !list.disableSelection && int(list.selectedIndex)==hit.index &&
						station && "frequency" in station && (!("enabled" in station) || station.enabled)) {
						if(list.onEntryPress is Function) list.onEntryPress(new MouseEvent(MouseEvent.CLICK));
						else if(Object(page).ProcessUserEvent is Function) Object(page).ProcessUserEvent("Activate",false);
						log("radio: single-tap station "+hit.index);
					}
					return 3;
				}
				// Native dialog choices are buttons, not inventory entries. A single deliberate tap
				// invokes their own list handler, with disabled/selection checks still in Bethesda code.
				if(getQualifiedClassName(root).indexOf("MessageBoxMenu")>=0 ||
					(page && getQualifiedClassName(page).indexOf("Pipboy_MapPage")>=0 && "MessageHolder_mc" in page && page["MessageHolder_mc"].visible)) {
					if("onEntryPress" in list && list.onEntryPress is Function) {
						list.onEntryPress(new MouseEvent(MouseEvent.CLICK));
						return 3;
					}
				}
				if(wasSelected) {
					log("tap: entry " + hit.index + " already selected in " + where);
					for(var n:DisplayObject=DisplayObject(list).parent;n;n=n.parent) {
						var transfer:Object=n;
						if("QuantityMenu_mc" in transfer && "ContainerList_mc" in transfer &&
							"onAccept" in transfer && transfer.onAccept is Function && stage.focus==list) {
							transfer.onAccept();
							var opened:Object=activeQuantity();
							noteQuantity(opened);
							if(!opened) log("transfer accept: no quantity dialog detected; focus="+(stage.focus?stage.focus.name+" "+getQualifiedClassName(stage.focus):"none"));
							return 3;
						}
					}
					if("onEntryPress" in list && list.onEntryPress is Function) {
						list.onEntryPress(new MouseEvent(MouseEvent.CLICK));return 3;
					}
					return 2;
				}
				log("tap: selected entry " + hit.index + " in " + where);
				return 1;
			} catch (e:Error) {
				log("tapAt failed (consumed safely): " + e.toString());
			} finally {releaseGesture(true);}
			return 3;
		}

		// The visible list entry under a_p: { list, index }, or null. Front-most children are searched first.
		private function entryAt(a_parent:DisplayObjectContainer,a_p:Point,a_depth:int):Object
		{
			if(!a_parent || a_depth>MAX_DEPTH || !shown(a_parent)) return null;
			if(listCapable(a_parent)) return listEntryHit(a_parent,a_p);
			for(var i:int=a_parent.numChildren-1;i>=0;--i) {
				var child:DisplayObject=a_parent.getChildAt(i);
				if(!child || !child.visible || child.alpha<=0 || child==this || child==parent) continue;
				if(listCapable(child)) {
					var hit:Object=listEntryHit(child,a_p);if(hit) return hit;
				} else if(child is DisplayObjectContainer) {
					var nested:Object=entryAt(child as DisplayObjectContainer,a_p,a_depth+1);if(nested) return nested;
				}
			}
			return null;
		}
		// Client pixels -> stage coordinates, assuming the menu is scaled to fit and centred (showAll).
		private function toStage(a_x:Number, a_y:Number, a_w:Number, a_h:Number):Point
		{
			var sw:Number = stage.stageWidth;
			var sh:Number = stage.stageHeight;
			if (a_w <= 0 || a_h <= 0 || sw <= 0 || sh <= 0) {
				scale = 1;
				return new Point(a_x, a_y);
			}
			scale = Math.min(a_w / sw, a_h / sh);
			var ox:Number = (a_w - sw * scale) / 2;
			var oy:Number = (a_h - sh * scale) / 2;
			return new Point((a_x - ox) / scale, (a_y - oy) / scale);
		}

		// ---- picking -------------------------------------------------------------------------------

		private function pick(a_p:Point,scope:DisplayObjectContainer=null):void
		{
			target = null;
			targetObj = null;
			targetKind = 0;targetPage=null;
			accum = 0;
			var found:Array = [];
			// The Pip-Boy keeps every page loaded; only the current one counts (otherwise e.g. the radio list
			// on a hidden page wins). Other menus: the whole movie.
			var page:DisplayObjectContainer = currentPipboyPage();
            if(scope) {
                var kind:int=scrollKind(scope);
                if(kind==1 && shown(scope)) {
                    var extent:Rectangle=listRegion(scope);
                    if(extent && extent.contains(a_p.x,a_p.y))
                        found.push({obj:scope,kind:kind,bounds:extent,row:rowHeight(scope,kind)});
                } else collect(scope,0,found,a_p);
            } else if(page) collect(page,0,found,a_p);
            else if(host is DisplayObjectContainer) collect(DisplayObjectContainer(host),0,found,a_p);
			candidates = found.length;
			var best:Object = null;
			var bestArea:Number = Number.MAX_VALUE;
			// 1. the smallest scrollable whose bounds contain the finger
			for each (var c:Object in found) {
				if (c.bounds.contains(a_p.x, a_p.y)) {
					var area:Number = c.bounds.width * c.bounds.height;
					if (area < bestArea) {
						bestArea = area;
						best = c;
					}
				}
			}
			// Only a hit inside the actual scroll region captures the gesture.

			if (best) {
				target = best.obj;
				targetObj = best.obj as DisplayObject;
				targetKind = best.kind;targetPage=page;
				rowPx = best.row;
				return;
			}
			// No generic wheel fallback: maps, previews and prompts own their own gestures.
		}

		private function currentPipboyPage():DisplayObjectContainer
		{
			try {
				var root:Object=menuRoot();
				if(root && "CurrentPage" in root && root.CurrentPage) return root.CurrentPage as DisplayObjectContainer;
			} catch (e:Error) {
			}
			return null;
		}

		private function collect(a_parent:DisplayObjectContainer, a_depth:int, a_out:Array,at:Point=null):void
		{
			if (a_depth > MAX_DEPTH) {
				return;
			}
			var n:int = a_parent.numChildren;
			for (var i:int = 0; i < n; ++i) {
				var child:DisplayObject = a_parent.getChildAt(i);
				if (!child || !child.visible || child.alpha <= 0 || child == this || child == parent) {
					continue;
				}
				var kind:int = scrollKind(child);
				if (kind) {
					var page:DisplayObjectContainer=currentPipboyPage();
					var pipList:Boolean=kind==1 && page && page.contains(child);
					var b:Rectangle = kind==1 && (pipList || mainRoot())?listRegion(child,pipList):child.getBounds(stage);
					if(!b) continue;
					var onStage:Rectangle = b.intersection(new Rectangle(0, 0, stage.stageWidth, stage.stageHeight));
					if (onStage.width > 4 && onStage.height > 4 && (!at || b.contains(at.x,at.y))) {
						a_out.push({ obj: child, kind: kind, bounds: b, row: rowHeight(child, kind) });
					}
					if (kind == 1) {
						continue;  // a list's entries are not separate scrollables
					}
				}
				if (child is DisplayObjectContainer) {
					collect(DisplayObjectContainer(child), a_depth + 1, a_out,at);
				}
			}
		}

		private function scrollKind(a_obj:DisplayObject):int
		{
			try {
				if (("scrollPosition" in a_obj) && ("maxScrollPosition" in a_obj)) {
					return uint(a_obj["maxScrollPosition"]) > 0 ? 1 : 0;
				}
				if (a_obj is TextField) {
					return TextField(a_obj).maxScrollV > 1 ? 2 : 0;
				}
			} catch (e:Error) {
			}
			return 0;
		}

		private function rowHeight(a_obj:DisplayObject, a_kind:int):Number
		{
			try {
				if (a_kind == 2) {
					var t:TextField = TextField(a_obj);
					return Math.max(8, t.getLineMetrics(0).height);
				}
				var holder:Object = a_obj is DisplayObjectContainer ? DisplayObjectContainer(a_obj).getChildByName("EntryHolder_mc") : null;
				var obj:Object=a_obj;
				if("GetClipByIndex" in obj && "numListItems" in obj && obj.numListItems>1) {
					var first:DisplayObject=obj.GetClipByIndex(0) as DisplayObject;
					var second:DisplayObject=obj.GetClipByIndex(1) as DisplayObject;
					if(first && second) {
						var spacing:Number=Math.abs(second.localToGlobal(new Point()).y-first.localToGlobal(new Point()).y);
						if(spacing>4) return spacing;
					}
				}
				if (holder && holder.numChildren > 1) {
					// spacing between entries, so gaps count too
					var gap:Number = Math.abs(holder.getChildAt(1).y - holder.getChildAt(0).y);
					if (gap > 4) {
						return gap;
					}
				}
				if (holder && holder.numChildren > 0 && holder.getChildAt(0).height > 4) {
					return holder.getChildAt(0).height;
				}
			} catch (e:Error) {
			}
			return DEFAULT_ROW;
		}

		private function describe():String
		{
			if (!targetObj) {
				return "none";
			}
			var kinds:Array = ["?", "list", "text", "wheel"];
			return kinds[targetKind] + " " + targetObj.name + " (" + getQualifiedClassName(targetObj) + "), row " + int(rowPx);
		}

		// ---- scrolling -----------------------------------------------------------------------------

		// a_stagePx > 0 moves the content up (shows later entries), like dragging a page up.
		private function scrollBy(a_stagePx:Number):Boolean
		{
			if (!target || !shown(targetObj) || (targetPage && currentPipboyPage()!==targetPage) ||
				(targetKind==1 && target.disableInput)) {
				releaseScroll();return false;
			}
            if(!isFinite(a_stagePx) || !isFinite(rowPx) || rowPx<=0) {releaseScroll();return false;}
			accum += a_stagePx;
			var steps:int = int(accum / rowPx);  // truncates toward zero
			if (steps == 0) {
				return true;
			}
			accum -= steps * rowPx;
			try {
				if (targetKind == 1) {
					var max:int = int(target.maxScrollPosition);
					var pos:int = int(target.scrollPosition);
					var next:int = Math.max(0, Math.min(max, pos + steps));
					if (next != pos) {
						target.scrollPosition = next;
					}
                    if(next!=pos+steps) accum=0; // no windup at native bounds
					return next != pos || (steps < 0 ? pos > 0 : pos < max);
				}
				if (targetKind == 2) {
					var t:TextField = TextField(target);
					var line:int = Math.max(1, Math.min(t.maxScrollV, t.scrollV + steps));
					var moved:Boolean = line != t.scrollV;
					t.scrollV = line;
					return moved;
				}
				if (targetKind == 3 && targetObj) {
					// wheel up (positive delta) shows earlier content
					targetObj.dispatchEvent(new MouseEvent(MouseEvent.MOUSE_WHEEL, true, false,
						targetObj.mouseX, targetObj.mouseY, null, false, false, false, false, -steps));
					return true;
				}
			} catch (e:Error) {
				log("scroll failed on " + describe() + ": " + e.toString());
				target = null;
			}
			return false;
		}

		private function flushScroll():void
		{
			if(!pendingScroll) return;
			var delta:Number=pendingScroll;pendingScroll=0;
            if(!targetObj || !targetObj.stage || activeQuantity()) {releaseScroll();return;}
            if(menuGesture && (menuGesture.ended || mainRoot()!==menuGesture.root ||
                mainState(menuGesture.root)!=menuGesture.state || !menuGesture.panel ||
                !shown(menuGesture.panel as DisplayObject) ||
                (targetObj!==menuGesture.panel && !menuGesture.panel.contains(targetObj)))) {releaseScroll();return;}
            if(controllerStyle && confirmationCaptured && !sameConfirmation(confirmationAtDown,confirmationState())) {
                confirmationInvalidated=true;releaseScroll();return;
            }
			for(var n:DisplayObject=targetObj;n;n=n.parent) if(!n.visible || n.alpha<=0) {releaseScroll();return;}
			if(!scrollBy(delta) && velocity!=0) releaseScroll();
		}

		private function onFrame(a_event:Event):void
		{
			if(disposed) return;
			if(probe && probe.visible && getTimer()>probeUntil) probe.visible=false;
			if(releasePending && getTimer()-releasedAt>=180) releaseGesture(true);
			if(perkGesture && (!perkGesture.grid.stage || !perkGesture.grid.visible ||
				(perkGesture.ended && getTimer()-perkGesture.endMs>350))) perkGesture=null;
			if(mapTapPoint && (getTimer()-mapTapTime>420 || !mapPageActive())) resetMapTap();
            if(pendingNavRoot && getTimer()>=pendingNavUntil) clearNavigationLease();
            if(statRoute) advanceStatRoute();
            if(pageTrace) observePageTrace();
            try {inventoryArrivalFrame();} catch(arrivalError:Error) {finishInventoryArrival();}
			recordSlideTiming(slide!=null && slide.active);
			if(slide && !slide.active) slide.expire();
			if(slide && slide.active) {
				try {
					// Main-page loading can temporarily have no CurrentPage; the
					// bounded pending job must survive that gap, not cancel on it.
					slide.advance(menuRoot(),currentPipboyPage(),confirmationState()!=null || mapCount>0,
                        !arrival || arrival.reveal>=0);
				} catch(slideError:Error) {slide.cancel();}
			}
            if(slide && slide.snapshots && !slide.active) {
                try {slide.warm(menuRoot(),currentPipboyPage(),arrival!=null || navStart!=null ||
                    pendingNavRoot!=null || mapCount>0 || quantityGesture!=null || confirmationState()!=null ||
                    releasePending || velocity!=0 || nativePreviewSelection!=null);}
                catch(warmError:Error) {slide.reset();}
            }
            advanceMapCenter();
            flushMapPinch();
            try {
                if(quantityPending) {
                    var sliderPoint:Point=quantityPending;quantityPending=null;
                    if(quantityDrag && activeQuantity()===quantityDrag) quantityAt(quantityDrag,sliderPoint,true);
                }
            } catch(quantityError:Error) {quantityPending=null;quantityDrag=null;log("quantity: frame update rejected");}
            try {flushPerkMotion();}
            catch(perkError:Error) {perkGesture=null;log("perk: frame motion rejected");}
            flushScroll();
			if (velocity == 0) {
				return;
			}
			if(activeQuantity() || !targetObj || !targetObj.stage || !targetObj.visible) {releaseScroll();return;}
			var now:int = getTimer();
			if(now>=flingUntil || flingRemaining<=0) {releaseScroll();return;}
			var dt:Number = Math.min(0.05,Math.max(0,(now - lastFrame) / 1000));
			lastFrame = now;
			var delta:Number=Math.min(flingRemaining,Math.abs(velocity*dt));
			flingRemaining-=delta;
			if (!scrollBy(velocity<0?-delta:delta)) {
				releaseScroll();  // hit the end of the list
				return;
			}
			velocity *= Math.exp(-friction * dt);
			if (Math.abs(velocity) < STOP_FLING) {
				releaseScroll();
			}
		}

		// The game still sends a click when a drag ends; don't let a scroll press the item under the finger.
		private function guardClick(a_event:Event):void
		{
			if (swallowClick) {
				a_event.stopImmediatePropagation();
				if (a_event.type != MouseEvent.CLICK) {
					swallowClick = false;
				}
			}
		}
	}
}
