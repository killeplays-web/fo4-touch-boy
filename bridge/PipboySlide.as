package {
    import flash.display.Bitmap;
    import flash.display.BitmapData;
    import flash.display.DisplayObject;
    import flash.display.DisplayObjectContainer;
    import flash.display.Sprite;
    import flash.geom.Matrix;
    import flash.geom.Point;
    import flash.geom.Rectangle;
    import flash.utils.getTimer;

    // Presentation only. Never changes the native tab index or re-parents a live page.
    public final class PipboySlide {
        public var enabled:Boolean=true;
        public var mainPages:Boolean=true;
        public var subtabs:Boolean=true;
        public var follow:Boolean=true;
        public var snapshots:Boolean=false;
        public var duration:int=300;
        private var layer:DisplayObjectContainer;
        private var logger:Function;
        private var job:Object=null;
        private var tracking:Object=null;
        private var captureFailed:Boolean=false;
        private var previous:Object=null;
        private var warmSurface:Object=null;
        private var warmProbe:Object=null;
        private var warmCheck:int=0;
        private var warmAttempt:int=0;
        private var motion:Function;
        public var syncPreview:Boolean=false;
        private var motionActive:Boolean=false;
        public function get active():Boolean {return job!=null || tracking!=null;}
        public function pendingMainTo(root:Object,index:int):Boolean {
            return job!=null && job.armed && !job.live && job.root===root && job.main && job.destination==index;
        }
        public function expire():void {
            if(!active && previous && getTimer()-previous.saved>8000) forgetPrevious();
            if(!active && warmSurface && getTimer()-warmSurface.saved>8000) forgetWarm();
        }
        public function PipboySlide(owner:DisplayObjectContainer,logFn:Function,motionFn:Function=null) {
            layer=owner;logger=logFn;motion=motionFn;
        }
        private function modelOffset(s:Object,fraction:Number,recede:Number=-1):void {
            if(!syncPreview || motion==null) return;
            try {
                if(recede<0) recede=Math.min(1,Math.abs(fraction)/.24);
                if(s && s.main==1 && isFinite(fraction) && isFinite(recede) &&
                    (Math.abs(fraction)>.0001 || recede>.0001)) {
                    motion(fraction,Math.max(0,Math.min(1,recede)));motionActive=true;
                } else if(motionActive) {motion(0,0);motionActive=false;}
            } catch(ignore:Error) {}
        }
        private function forgetPrevious():void {
            var old:Object=previous;previous=null;
            if(old && old.data) {
                try {old.data.dispose();} catch(ignore:Error) {}
            }
        }
        private function forgetWarm():void {
            var old:Object=warmSurface;warmSurface=null;warmProbe=null;
            if(old && old.data) {
                try {old.data.dispose();} catch(ignore:Error) {}
            }
        }
        public function reset():void {cancel();forgetPrevious();forgetWarm();}
        private function viewStamp(root:Object,page:DisplayObject):String {
            // A frozen surface is only a visual sample. Validate the live
            // source selection/scroll before using it as the outgoing page.
            try {
                var p:Object=page,d:Object=root.DataObj;
                if(!p || !d) return "";
                var list:Object=("List_mc" in p)?p.List_mc:null;
                var value:String=int(d.CurrentPage)+":"+int(d.CurrentTab)+":"+
                    (list?int(list.scrollPosition)+":"+int(list.selectedIndex)+":"+
                        (list.entryList?int(list.entryList.length):-1):"-");
                if(int(d.CurrentPage)==1) {
                    var stamp:Object=inventoryStamp(root);
                    if(!stamp) return "";
                    value+=":"+stamp.count+":"+stamp.hash+":"+stamp.sort;
                }
                // Other main pages are not yet proven stable for an idle
                // snapshot: map/STAT/radio can change without selection.
                else return "";
                return value;
            } catch(ignore:Error) {return "";}
            return "";
        }
        public function warm(root:Object,page:DisplayObject,blocked:Boolean):void {
            if(!snapshots || captureFailed || !enabled || active || blocked) {warmProbe=null;return;}
            var now:int=getTimer();
            if(now-warmCheck<120) return;
            warmCheck=now;
            try {
                var current:Object=state(root,page);
                if(!current || current.main!=1 || !visiblePage(page)) {forgetWarm();return;}
                var r:Rectangle=region(root);
                var stamp:String=viewStamp(root,page);
                if(!r || !stamp.length || Math.abs(localWidth(page,r))<10) {forgetWarm();return;}
                if(warmSurface && warmSurface.root===root && same(warmSurface.state,current) &&
                    warmSurface.region.equals(r) && warmSurface.stamp==stamp && now-warmSurface.saved<=8000) return;
                if(warmSurface) forgetWarm();
                if(!warmProbe || warmProbe.root!==root || !same(warmProbe.state,current) ||
                    !warmProbe.region.equals(r) || warmProbe.stamp!=stamp) {
                    warmProbe={root:root,state:current,region:r,stamp:stamp,at:now};return;
                }
                if(now-warmProbe.at<150 || now-warmAttempt<500) return;
                warmAttempt=now;
                var data:BitmapData=capture(page,r);
                if(data) warmSurface={root:root,state:current,region:r.clone(),stamp:stamp,data:data,saved:now};
                warmProbe=null;
            } catch(ignore:Error) {forgetWarm();}
        }
        private function takeWarm(root:Object,current:Object,r:Rectangle):BitmapData {
            var old:Object=warmSurface;
            if(!old) return null;
            if(old.root!==root || !same(old.state,current) || !old.region.equals(r) ||
                getTimer()-old.saved>8000 || old.stamp!=viewStamp(root,current.page)) {forgetWarm();return null;}
            var data:BitmapData=old.data;
            old.data=null;forgetWarm();
            return data;
        }
        // Read-only observation; never mutate the inventory filter or selected tab.
        private function inventoryStamp(root:Object):Object {
            try {
                var d:Object=root.DataObj;
                if(!d || !("InvItems" in d) || !d.InvItems) return null;
                var items:Array=d.InvItems as Array;
                if(!items || items.length>2048) return null;
                var hash:uint=2166136261;
                for(var i:int=0;i<items.length;++i) {
                    var e:Object=items[i];if(!e) continue;
                    var s:String=String(e.nodeID)+":"+String(e.text)+":"+String(e.count)+":"+String(e.filterFlag);
                    for(var k:int=0;k<s.length;++k) hash=uint((hash^s.charCodeAt(k))*16777619);
                }
                return {count:items.length,hash:hash,sort:("SortMode" in d)?int(d.SortMode):0};
            } catch(ignore:Error) {}
            return null;
        }
        private function sameStamp(a:Object,b:Object):Boolean {
            return a!=null && b!=null && a.count==b.count && a.hash==b.hash && a.sort==b.sort;
        }
        private function log(s:String):void {if(logger!=null) logger("slide: "+s);}
        private function state(root:Object,page:DisplayObject):Object {
            if(!root || !root.DataObj || !page) return null;
            var label:String="";
            try {
                var tf:Object=root.Header_mc.TabHeader_mc.AlphaHolder.Selected.textField_tf;
                if(tf && tf.visible) label=String(tf.text).replace(/^\s+|\s+$/g,"");
            } catch(ignore:Error) {}
            return {page:page,main:int(root.DataObj.CurrentPage),sub:int(root.DataObj.CurrentTab),label:label};
        }
        private function same(a:Object,b:Object):Boolean {
            return a!=null && b!=null && a.page===b.page && a.main==b.main && a.sub==b.sub && a.label==b.label;
        }
        private function changed(a:Object,b:Object,main:Boolean):Boolean {
            if(!a || !b) return false;
            if(main) return a.main!=b.main && a.page!==b.page;
            return a.main==b.main && (a.sub!=b.sub || a.page!==b.page ||
                (a.label.length>0 && b.label.length>0 && a.label!=b.label));
        }
        private function visiblePage(p:DisplayObject):Boolean {
            if(!p || !p.stage || !p.parent) return false;
            for(var o:DisplayObject=p;o;o=o.parent) if(!o.visible || o.alpha<=0) return false;
            return true;
        }
        private function region(root:Object):Rectangle {
            if(!layer.stage) return null;
            var a:Point=layer.globalToLocal(new Point(0,0));
            var b:Point=layer.globalToLocal(new Point(layer.stage.stageWidth,layer.stage.stageHeight));
            var r:Rectangle=new Rectangle(Math.floor(Math.min(a.x,b.x)),Math.floor(Math.min(a.y,b.y)),
                Math.ceil(Math.abs(b.x-a.x)),Math.ceil(Math.abs(b.y-a.y)));
            // Leave the root-owned header and footer stationary.
            var h:DisplayObject=root.Header_mc as DisplayObject;
            var bottom:DisplayObject=("BottomBar_mc" in root)?root.BottomBar_mc as DisplayObject:null;
            if(h && h.visible) {var y:Number=Math.max(r.y,Math.ceil(h.getBounds(layer).bottom));r.height=r.bottom-y;r.y=y;}
            if(bottom && bottom.visible) r.height=Math.min(r.bottom,Math.floor(bottom.getBounds(layer).top))-r.y;
            if(r.width<100 || r.height<100 || r.width>1200 || r.height>1000 || r.width*r.height>1000000) return null;
            return r;
        }
        private function localWidth(p:DisplayObject,r:Rectangle):Number {
            if(!visiblePage(p) || p.getBounds(layer).intersection(r).width<40) return 0;
            var a:Point=p.parent.globalToLocal(layer.localToGlobal(new Point()));
            var b:Point=p.parent.globalToLocal(layer.localToGlobal(new Point(r.width,0)));
            return isFinite(b.x-a.x) && Math.abs(b.y-a.y)<1?b.x-a.x:0;
        }
        private function clipPage(j:Object,p:DisplayObject,r:Rectangle):Boolean {
            if(!p || !p.parent) return false;
            // A pre-existing native mask belongs to the original UI; leave it alone.
            if(p.mask) return true;
            var mask:Sprite=null;
            try {
                var parent:DisplayObjectContainer=p.parent;
                var a:Point=parent.globalToLocal(layer.localToGlobal(r.topLeft));
                var b:Point=parent.globalToLocal(layer.localToGlobal(new Point(r.right,r.top)));
                var c:Point=parent.globalToLocal(layer.localToGlobal(r.bottomRight));
                var d:Point=parent.globalToLocal(layer.localToGlobal(new Point(r.left,r.bottom)));
                mask=new Sprite();mask.mouseEnabled=false;mask.mouseChildren=false;
                mask.graphics.beginFill(0xffffff);
                mask.graphics.moveTo(a.x,a.y);mask.graphics.lineTo(b.x,b.y);
                mask.graphics.lineTo(c.x,c.y);mask.graphics.lineTo(d.x,d.y);
                mask.graphics.lineTo(a.x,a.y);mask.graphics.endFill();
                parent.addChild(mask);j.clipMask=mask;
                p.mask=mask;
                if(p.mask===mask) return true;
                if(mask.parent) mask.parent.removeChild(mask);
                j.clipMask=null;return false;
            } catch(ignore:Error) {
                try {if(mask && p.mask===mask) p.mask=null;
                    if(mask && mask.parent) mask.parent.removeChild(mask);} catch(ignore2:Error) {}
                j.clipMask=null;
            }
            return false;
        }
        private function restore(j:Object):void {
            if(!j) return;
            try {
                var p:DisplayObject=j.live as DisplayObject;
                if(p && p.parent===j.parent && Math.abs(p.x-Number(j.lastX))<.02) p.x=j.baseX;
            } catch(ignore:Error) {}
            try {
                if(p && j.clipMask && p.mask===j.clipMask) p.mask=null;
                if(j.clipMask && j.clipMask.parent) j.clipMask.parent.removeChild(j.clipMask);
                j.clipMask=null;
            } catch(ignoreMask:Error) {}
            try {
                if(j.adjBitmap) j.adjBitmap.bitmapData=null;
                if(j.adjHolder && j.adjHolder.parent) j.adjHolder.parent.removeChild(j.adjHolder);
                j.adjBitmap=null;j.adjHolder=null;
            } catch(ignoreAdjacent:Error) {}
        }
        public function cancel():void {
            modelOffset(null,0);
            var t:Object=tracking;tracking=null;restore(t);
            var j:Object=job;job=null;
            if(!j) return;
            restore(j.hold);j.hold=null;
            restore(j);
            try {
                if(j.holder && j.holder.parent) j.holder.parent.removeChild(j.holder);
                if(j.bitmap) j.bitmap.bitmapData=null;
                if(j.data) j.data.dispose();
            } catch(ignore2:Error) {}
        }
        // Raw displacement is normalized against the whole physical screen.
        // Direct tracking near the origin; bounded resistance when no adjacent surface exists.
        private function dragAmount(v:Number,cached:Boolean):Number {
            var x:Number=Math.min(1,Math.abs(v));
            if(cached) return (v<0?-1:1)*Math.min(.85,x);
            var d:Number=x<=.12?x:.12+.16*(1-Math.exp(-(x-.12)/.16));
            return (v<0?-1:1)*d;
        }
        // A new touch does not necessarily mean navigation. Keep a valid
        // settling animation running until the next swipe actually captures it.
        public function touchDown():void {
            if(tracking && !tracking.returning) releaseBack();
        }
        private function takeOver(root:Object,page:DisplayObject,main:Boolean):Boolean {
            if(tracking && tracking.returning) {
                var old:Object=tracking;
                if(old.root!==root || !same(old.current,state(root,page)) || !visiblePage(page) ||
                    page.parent!==old.parent || (old.clipMask && page.mask!==old.clipMask) ||
                    Math.abs(page.x-Number(old.lastX))>.02) {cancel();return false;}
                // The outgoing snapshot is not part of the live page. Keep
                // its return intact rather than visibly dropping it midway.
                if(old.adjHolder && old.adjHolder.visible) return false;
                old.main=main;old.returning=false;old.startAmount=old.amount;old.adjacent=false;
                return true;
            }
            if(job) {
                var j:Object=job;
                // Do not steal an unconfirmed native transition or discard a
                // visible outgoing surface. It will finish on its own.
                if(!j.live || j.bitmap) return false;
                var current:Object=state(root,page);
                if(j.root!==root || j.live!==page || !same(j.current,current) || !visiblePage(page) ||
                    page.parent!==j.parent || (j.clipMask && page.mask!==j.clipMask) ||
                    Math.abs(page.x-Number(j.lastX))>.02 || !isFinite(j.width) || Math.abs(j.width)<10) {
                    cancel();return false;
                }
                var amount:Number=(page.x-j.baseX)/j.width;
                if(!isFinite(amount)) {cancel();return false;}
                // Transfer the mask and the original baseline; don't restore
                // x first, which would cause a visible snap between gestures.
                tracking={root:root,current:current,live:page,parent:j.parent,baseX:j.baseX,lastX:j.lastX,
                    width:j.width,main:main,region:j.region,clipMask:j.clipMask,adjacent:false,
                    amount:amount,startAmount:amount,returning:false};
                j.clipMask=null;job=null;
                log("live slide handed off at "+amount.toFixed(3));
                return true;
            }
            return false;
        }
        public function track(root:Object,page:DisplayObject,main:Boolean,fraction:Number):Boolean {
            if(!enabled || !follow || (main?!mainPages:!subtabs) || !isFinite(fraction)) return false;
            try {
                if(job || (tracking && tracking.returning)) {
                    if(!takeOver(root,page,main)) return false;
                }
                if(!tracking) {
                    var r:Rectangle=region(root),s:Object=state(root,page);
                    if(!r || !s) return false;
                    var w:Number=localWidth(page,r);
                    if(Math.abs(w)<10) return false;
                    tracking={root:root,current:s,live:page,parent:page.parent,baseX:page.x,lastX:page.x,width:w,main:main,region:r,adjacent:false,amount:0,startAmount:0,returning:false};
                    if(!clipPage(tracking,page,r)) {cancel();return false;}
                    // Only a route observed in this very menu session is eligible.
                    if(previous && (getTimer()-previous.saved>8000 || previous.root!==root)) forgetPrevious();
                    if(snapshots && previous && same(previous.from,s) && previous.main==main &&
                        previous.region.equals(r) &&
                        (!(s.main==1 || previous.toMain==1) || sameStamp(previous.stamp,inventoryStamp(root)))) {
                        tracking.adjacent=true;
                    }
                }
                var t:Object=tracking;
                if(t.root!==root || t.main!=main || !same(t.current,state(root,page)) ||
                    (t.clipMask && page.mask!==t.clipMask) || !visiblePage(page) || page.parent!==t.parent || Math.abs(page.x-Number(t.lastX))>.02) {
                    cancel();return false;
                }
                var v:Number=Math.max(-1,Math.min(1,fraction));
                var useAdjacent:Boolean=t.adjacent && previous && v*previous.dir<0;
                var base:Number=Number(t.startAmount);
                if(!isFinite(base)) base=0;
                var limit:Number=Math.max(Math.abs(base),useAdjacent?.85:.28);
                var amount:Number=Math.max(-limit,Math.min(limit,base+dragAmount(v,useAdjacent)));
                if(useAdjacent && !t.adjHolder) {
                    var clip:Sprite=new Sprite();clip.mouseEnabled=false;clip.mouseChildren=false;
                    clip.x=t.region.x;clip.y=t.region.y;clip.scrollRect=new Rectangle(0,0,t.region.width,t.region.height);
                    var bitmap:Bitmap=new Bitmap(previous.data);bitmap.smoothing=true;
                    clip.addChild(bitmap);layer.addChild(clip);t.adjHolder=clip;t.adjBitmap=bitmap;
                }
                t.returning=false;
                if(t.adjHolder) t.adjHolder.visible=useAdjacent;
                // Apply the latest sample immediately; do not chase a stale target on ENTER_FRAME.
                applyTracking(t,amount);
                return true;
            } catch(e:Error) {cancel();return false;}
            return false;
        }
        private function applyTracking(t:Object,amount:Number):void {
            var p:DisplayObject=t.live as DisplayObject;
            t.amount=amount;
            p.x=t.baseX+t.width*amount;t.lastX=p.x;
            if(t.adjHolder && t.adjHolder.visible && previous)
                t.adjBitmap.x=(previous.dir+amount)*t.region.width;
            modelOffset(t.current,amount);
        }
        // Return to the origin without abandoning a still-owned raw gesture.
        // No new tracking object or mask is created on a neutral/virtual route.
        public function neutral(root:Object,page:DisplayObject,main:Boolean):Boolean {
            try {
                if(!finishAllowed(root,page,main)) {if(tracking) cancel();return false;}
                if(tracking.adjHolder) tracking.adjHolder.visible=false;
                var base:Number=Number(tracking.startAmount);
                applyTracking(tracking,isFinite(base)?base:0);return true;
            } catch(e:Error) {cancel();return false;}
            return false;
        }
        public function releaseBack():void {
            if(!tracking) {cancel();return;}
            if(tracking.returning) return;
            if(Math.abs(tracking.amount)<.001) {cancel();return;}
            tracking.returning=true;tracking.returnStart=getTimer();
            tracking.returnAmount=tracking.amount;
            tracking.returnDuration=Math.max(110,Math.min(240,110+Math.abs(tracking.amount)*220));
        }
        public function finishAllowed(root:Object,page:DisplayObject,main:Boolean):Boolean {
            try {
                return tracking!=null && !tracking.returning && tracking.root===root && tracking.main==main &&
                    same(tracking.current,state(root,page)) && visiblePage(page) &&
                    (!tracking.clipMask || page.mask===tracking.clipMask) &&
                    page.parent===tracking.parent && Math.abs(page.x-Number(tracking.lastX))<.02;
            } catch(e:Error) {return false;}
            return false;
        }
        private function capture(p:DisplayObject,r:Rectangle):BitmapData {
            var data:BitmapData=null;
            try {
                var o:Point=layer.globalToLocal(p.localToGlobal(new Point()));
                var x:Point=layer.globalToLocal(p.localToGlobal(new Point(1,0)));
                var y:Point=layer.globalToLocal(p.localToGlobal(new Point(0,1)));
                var m:Matrix=new Matrix(x.x-o.x,x.y-o.y,y.x-o.x,y.y-o.y,o.x-r.x,o.y-r.y);
                var started:int=getTimer();
                data=new BitmapData(int(r.width),int(r.height),true,0);
                data.draw(p,m,null,null,new Rectangle(0,0,r.width,r.height),true);
                var nonempty:Rectangle=data.getColorBoundsRect(0xff000000,0,false);
                if(!nonempty || nonempty.width<2 || nonempty.height<2) throw new Error("empty capture");
                var cost:int=getTimer()-started;
                // GFx's synchronous texture mapping may stall the advance thread.
                // One slow attempt disables captures for this bridge lifetime.
                if(cost>24) throw new Error("capture budget exceeded: "+cost+" ms");
                log("capture "+int(r.width)+"x"+int(r.height)+" "+cost+" ms");
                return data;
            } catch(e:Error) {
                if(data) data.dispose();
                captureFailed=true;log("capture unavailable; live fallback: "+e.toString());return null;
            }
            return null;
        }
        // Restore the outgoing clip before native navigation. Consume only
        // a validated idle snapshot; never draw on gesture release.
        public function prepare(root:Object,page:DisplayObject,direction:int,main:Boolean,expectedLabel:String="",expectedIndex:int=-1):void {
            var amount:Number=0;
            if(tracking && tracking.root===root && tracking.live===page && tracking.main==main &&
                Math.abs(page.x-Number(tracking.lastX))<.02) {
                amount=(tracking.lastX-tracking.baseX)/tracking.width;
                if(!isFinite(amount) || amount*direction>0) amount=0;
                amount=Math.max(-.85,Math.min(.85,amount));
            }
            cancel();
            if(!enabled || (main?!mainPages:!subtabs) || Math.abs(direction)!=1 || !visiblePage(page)) return;
            try {
                var old:Object=state(root,page),r:Rectangle=region(root);
                if(!old || !r || Math.abs(localWidth(page,r))<10) return;
                job={root:root,old:old,region:r,dir:direction,main:main,armed:false,deadline:getTimer()+700,
                    observed:null,data:null,live:null,holder:null,bitmap:null,baseX:0,lastX:0,start:0,shift:0,
                    fromAmount:main?0:amount,releaseAmount:Math.abs(amount),hold:null,expectedLabel:expectedLabel,expectedIndex:expectedIndex,
                    destination:main?(expectedIndex>=0?expectedIndex:old.main+direction):-1};
                if(snapshots && !captureFailed) {
                    job.data=takeWarm(root,old,r);
                    if(job.data) {
                        // Main-page transforms must still be restored before
                        // unload; the outgoing bitmap retains the drag offset.
                        if(main) job.fromAmount=amount;
                        if(old.main==1) job.stamp=inventoryStamp(root);
                    }
                }
                // Retain the release displacement during the bounded native
                // request. Never change selected indices to obtain a preview.
                if(amount!=0 && !main) {
                    var width:Number=localWidth(page,r);
                    if(Math.abs(width)>10) {
                        var hold:Object={live:page,parent:page.parent,baseX:page.x,lastX:page.x};
                        job.hold=hold;
                        if(clipPage(hold,page,r)) {
                            page.x=hold.baseX+width*amount;hold.lastX=page.x;
                            modelOffset(old,amount);
                        } else {restore(hold);job.hold=null;job.fromAmount=0;}
                    }
                }
            } catch(e:Error) {cancel();log("prepare skipped: "+e.toString());}
        }
        public function accepted(ok:Boolean):void {
            if(!job) return;
            if(!ok) {cancel();return;}
            job.armed=true;
        }
        private function showOutgoing(j:Object):void {
            if(!j.data || j.bitmap) return;
            var r:Rectangle=j.region;
            var clip:Sprite=new Sprite();clip.mouseEnabled=false;clip.mouseChildren=false;
            clip.x=r.x;clip.y=r.y;clip.scrollRect=new Rectangle(0,0,r.width,r.height);
            var bitmap:Bitmap=new Bitmap(j.data);bitmap.smoothing=true;
            bitmap.x=j.fromAmount*r.width;
            clip.addChild(bitmap);layer.addChild(clip);
            j.holder=clip;j.bitmap=bitmap;
        }
        private function begin(j:Object,current:Object):Boolean {
            restore(j.hold);j.hold=null;
            var p:DisplayObject=current.page as DisplayObject,r:Rectangle=j.region;
            var w:Number=localWidth(p,r);
            if(Math.abs(w)<10) return false;
            j.shift=w*(j.data?(j.dir+j.fromAmount):j.dir*Math.max(.16,.30-Math.abs(j.fromAmount)*.45));
            j.baseX=p.x;j.lastX=p.x;j.live=p;j.parent=p.parent;j.current=current;j.width=w;
            if(!clipPage(j,p,r)) return false;
            showOutgoing(j);
            j.start=getTimer();
            // A committed drag has already traveled part of the route. Taps retain the full duration.
            j.duration=Math.max(100,duration*(1-Math.min(.45,j.releaseAmount*.75)));
            // Grow the incoming model from the positive scale floor
            // regardless of whether the outgoing page had a bitmap.
            j.recede=1;
            p.x=j.baseX+j.shift;j.lastX=p.x;
            modelOffset(current,j.shift/j.width,j.recede);
            log((j.main?"main":"subtab")+" confirmed; "+(j.data?"two-sided":"live")+" slide");
            return true;
        }
        public function advance(root:Object,page:DisplayObject,blocked:Boolean,ready:Boolean=true):void {
            try {
                if(tracking) {
                    if(blocked || (tracking.clipMask && page && page.mask!==tracking.clipMask) || !same(tracking.current,state(root,page)) ||
                        tracking.root!==root || !visiblePage(page) || page.parent!==tracking.parent ||
                        Math.abs(page.x-Number(tracking.lastX))>.02) {cancel();return;}
                    var tr:Object=tracking;
                    var tick:int=getTimer();
                    if(tr.returning) {
                        var back:Number=Math.max(0,Math.min(1,(tick-tr.returnStart)/tr.returnDuration));
                        applyTracking(tr,tr.returnAmount*Math.pow(1-back,3));
                        if(back>=1) cancel();
                    } else {
                        // No interpolation lag during a held drag; renew the native preview lease.
                        modelOffset(tr.current,tr.amount);
                    }
                    return;
                }
                var j:Object=job;
                if(!j) {if(previous && getTimer()-previous.saved>8000) forgetPrevious();return;}
                if(blocked || !layer.stage || root!==j.root) {cancel();return;}
                var now:int=getTimer();
                if(!j.armed) {if(now>=j.deadline) cancel();return;}
                var current:Object=state(root,page);
                if(!j.live) {
                    if(now>=j.deadline) {cancel();return;}
                    if(!changed(j.old,current,j.main) || !visiblePage(page) ||
                        (j.main && current.main!=j.destination)) {
                        j.observed=null;
                        // Refresh only while the outgoing page remains authoritative.
                        if(j.hold && same(j.old,current) && visiblePage(page))
                            modelOffset(j.old,j.fromAmount);
                        else {restore(j.hold);j.hold=null;modelOffset(null,0);}
                        return;
                    }
                    // A changed native index can precede a mod's header redraw.
                    // Restore the outgoing hold while waiting, so custom content
                    // is never left clipped or displaced by an unconfirmed route.
                    if((!j.main && j.expectedIndex>=0 && current.sub!=j.expectedIndex) ||
                        (j.expectedLabel.length && current.label.replace(/^\s+|\s+$/g,"").replace(/^\$/,"").toUpperCase()!=j.expectedLabel)) {
                        restore(j.hold);j.hold=null;modelOffset(null,0);
                        return;
                    }
                    if(j.main) {
                        // Never leave the departing page displaced during load.
                        restore(j.hold);j.hold=null;modelOffset(null,0);
                        // The page and native index must both be authoritative.
                        // A tabbed page needs a valid native tab and nonblank
                        // selected header. Virtual/unknown layouts fail closed.
                        var candidate:Object=page;
                        if(!candidate || !("TabNames" in candidate)) {cancel();return;}
                        var names:Object=candidate.TabNames;
                        if(names && names.length>0 && (current.sub<0 ||
                            current.sub>=names.length || names[current.sub]==null ||
                            !String(names[current.sub]).replace(/^\s+|\s+$/g,"").length ||
                            !current.label.length)) {j.observed=null;return;}
                        if(!same(j.observed,current) || j.observedParent!==page.parent ||
                            Math.abs(Number(j.observedX)-page.x)>.02) {
                            j.observed=current;j.observedParent=page.parent;
                            j.observedX=page.x;j.observedAt=now;return;
                        }
                        if(now-int(j.observedAt)<25) return;
                    }
                    if(!ready) {
                        // The live page is still being populated. Keep a
                        // real cached outgoing surface, if available.
                        showOutgoing(j);return;
                    }
                    if(!begin(j,current)) cancel();
                    return;
                }
                var p:DisplayObject=j.live as DisplayObject;
                if(!same(j.current,current) || !visiblePage(p) || p.parent!==j.parent ||
                    (j.clipMask && p.mask!==j.clipMask) ||
                    Math.abs(p.x-Number(j.lastX))>.02) {cancel();return;}
                var t:Number=Math.min(1,Math.max(0,(now-j.start)/j.duration));
                var q:Number=j.releaseAmount>.015?1-Math.pow(1-t,3):t*t*(3-2*t);
                p.x=j.baseX+j.shift*(1-q);j.lastX=p.x;
                if(j.bitmap) j.bitmap.x=(j.fromAmount*(1-q)-j.dir*q)*j.region.width;
                modelOffset(current,j.shift*(1-q)/j.width,j.recede*(1-q));
                if(t>=1) {
                    // Transfer the one outgoing surface into a short-lived reverse-route
                    // cache. At most two pixel buffers exist (cached + current capture).
                    if(j.data) {
                        forgetPrevious();
                        // A jump across multiple tabs is not an adjacent page.
                        // Cache only a real neighboring native route; never
                        // preview STAT as the neighbor of MAP, for example.
                        var delta:int=j.main?current.main-j.old.main:current.sub-j.old.sub;
                        if(delta==j.dir) {
                            previous={root:root,from:current,toMain:j.old.main,main:j.main,dir:-j.dir,
                                region:j.region.clone(),data:j.data,saved:now,stamp:j.stamp?j.stamp:inventoryStamp(root)};
                            j.data=null;
                        }
                    }
                    cancel();
                }
            } catch(e:Error) {cancel();log("canceled safely: "+e.toString());}
        }
    }
}
