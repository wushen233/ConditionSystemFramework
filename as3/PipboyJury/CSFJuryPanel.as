package {
    import flash.display.Sprite;
    import flash.display.Shape;
    import flash.display.Graphics;
    import flash.geom.Point;
    import flash.events.Event;
    import flash.utils.getDefinitionByName;
    import flash.text.TextField;
    import flash.text.TextFormat;

    public class CSFJuryPanel extends Sprite {
        private static var panel:CSFJuryPanel;
        private var hidden:Array = [];
        private var owner:Object, menu:Object, model:Object, metrics:Object;
        private var titleField:TextField;
        private var oldTitle:String;
        private var pageStrip:Object;
        private var oldLeft:Number, oldRight:Number;
        private var repairLines:Shape;
        private var last:String = "";
        private var fields:Array = [];
        private var used:int;
        private static const ink:uint = 0xffffff;

        private var targetHost:Sprite;
        private var shapes:Array = [];
        private var shapeCount:int;
        private var targetState:Object;
        private var targetClip:Object;

        public static function scopedQuery(code:Object,query:String):String {
            if (code.inlineTab) {
                if (code.juryPreviousQuery === undefined) {
                    code.juryPreviousQuery = query;
                    return "";
                }
            } else if (code.juryPreviousQuery !== undefined) {
                query = code.juryPreviousQuery;
                delete code.juryPreviousQuery;
            }
            return query;
        }

        public static function filterRows(page:Object,rows:Array,query:String,matches:Function):Array {
            var shown:Array = [];
            for each (var row:Object in rows) {
                var data:Object = page.juryModel ? page.juryModel["r"+row.FusionRowId] : null;
                if (data) applyMarks(row,data);
                if (matches(row.text,query)) shown.push(row);
            }
            page.empty = shown.length == 0;
            return shown;
        }

        private static function applyMarks(entry:Object,data:Object):void {
            entry.equipState = data.equipped ? 1 : 0;
            entry.favorite = data.favorite ? 1 : 0;
            entry.isLegendary = Boolean(data.legendary);
        }

        private function targetRow(data:Object,m:Object,target:Object,rows:Object,drawIcon:Function,decorate:Function,first:Object):Boolean {
            if (!targetHost) {
                targetHost = new Sprite();
                addChild(targetHost);
                targetState = {iconShape:null,icon:"",color:-1,cells:[]};
            }
            var row:Object = target && target.nodeID != null ? rows[String(target.nodeID)] : null;
            var key:String = data.icon ? data.icon : (row && row.icon ? row.icon : "");
            try {
                if (!targetClip) {
                    var entryClass:Class = first.constructor as Class;
                    targetClip = new entryClass();
                    targetHost.addChild(targetClip as Sprite);
                    targetClip.selected = false;
                    targetState.x = targetClip.textField.x;
                    targetState.width = targetClip.textField.width;
                }
                targetHost.y = -2.04*m.height-m.top;
                if (targetState.model !== data || targetState.metrics !== m) {
                    var entry:Object = {text:data.title,count:1,taggedForSearch:false};
                    applyMarks(entry,data);
                    targetClip.SetEntryText(entry,"text");
                    targetState.model = data;
                    targetState.metrics = m;
                }
                var info:Object = {juryTarget:true,icon:key,iconForm:data.form,node:row ? row.node : null,
                    tint:row ? row.tint : null,locked:data.locked,favoriteKey:data.favoriteKey,stars:data.legendary ? 1 : 0};
                decorate(targetHost,m,targetClip,targetClip.textField,targetState,info,[]);
                targetState.deco.x = targetState.deco.y = 0;
                targetState.deco.scaleX = targetState.deco.scaleY = 1;
                return true;
            } catch (e:Error) {
                while (targetHost.numChildren) targetHost.removeChildAt(0);
                targetHost.y = 0;
                targetClip = null;
                targetState = {iconShape:null,icon:"",color:-1,cells:[]};
            }
            drawIcon(targetHost,targetState,key,data.form,row ? row.node : null,
                m.height*.65,-2.04*m.height+(m.height-m.icon)/2,m.icon,row && row.tint != null ? uint(row.tint) : ink);
            return key.length > 0;
        }

        public static function inventoryRow(page:Object,list:Object,clip:Object,formRows:Object,rows:Object,fallback:Object):Object {
            try {
                if (fallback && fallback.juryTarget) return fallback;
                var shown:Object = list.entryList[clip.itemIndex];
                var data:Object = page.juryModel["r"+shown.FusionRowId];
                if (!data) return fallback;
                var match:Object = formRows[String(data.form)];
                for each (var row:Object in rows) {
                    if (!row || uint(row.iconForm) != uint(data.form)) continue;
                    if (data.icon && row.icon == data.icon) {
                        match = row;
                        break;
                    }
                    if (!match || match.tint == null) match = row;
                }
                if ("EquipIcon_mc" in clip && clip.EquipIcon_mc) clip.EquipIcon_mc.visible = Boolean(data.equipped);
                if ("FavIcon_mc" in clip && clip.FavIcon_mc) clip.FavIcon_mc.visible = Boolean(data.favorite);
                if ("LegendaryIcon_mc" in clip && clip.LegendaryIcon_mc) clip.LegendaryIcon_mc.visible = Boolean(data.legendary);
                var same:Boolean = match && (!data.icon || match.icon == data.icon);
                return {icon:data.icon ? data.icon : (match ? match.icon : ""),iconForm:data.form,
                    locked:data.locked,favoriteKey:data.favoriteKey,stars:data.legendary ? 1 : 0,
                    node:same ? match.node : null,tint:match ? match.tint : null,tagged:same && match.tagged};
            } catch (e:Error) {}
            return fallback;
        }

        public static function reset():void {
            if (!panel) return;
            var old:CSFJuryPanel = panel;
            panel = null;
            old.removeEventListener(Event.ENTER_FRAME,old.displayApparel);
            if (old.parent) old.parent.removeChild(old);
            if (old.titleField) old.titleField.text = old.oldTitle;
            if (old.pageStrip) {
                old.pageStrip.Selector_Left.x = old.oldLeft;
                old.pageStrip.Selector_Right.x = old.oldRight;
            }
            if (old.repairLines && old.repairLines.parent) old.repairLines.parent.removeChild(old.repairLines);
            if (old.targetHost && old.targetHost.parent) old.targetHost.parent.removeChild(old.targetHost);
            for each (var item:Object in old.hidden) {
                if (item.maskAlpha) item.clip.alpha = item.alpha;
                item.clip.visible = item.was;
            }
            try { old.menu.ButtonHintBar_mc.SetButtonHintData(old.owner.buttonHintDataV); } catch (e:Error) {}
        }

        private function navigation(data:Object):void {
            var header:Object = menu.Header_mc;
            if (!header) return;
            hide(header.TabHeader_mc);
            var pages:Object = header.PageHeader_mc;
            if (!pages) return;
            for each (var key:String in ["INV_tf","DATA_tf","MAP_tf","RADIO_tf"]) hide(pages[key]);
            if (!titleField) {
                titleField = pages.STAT_tf as TextField;
                if (titleField) oldTitle = titleField.text;
            }
            var caption:String = data.heading;
            if (titleField && titleField.text != caption) titleField.text = caption;
            if (!titleField || !pages.Selector_Left || !pages.Selector_Right) return;
            if (!pageStrip) {
                pageStrip = pages;
                oldLeft = pages.Selector_Left.x;
                oldRight = pages.Selector_Right.x;
                repairLines = new Shape();
                pages.addChild(repairLines);
            }
            hide(pages.getChildByName("leftLine"));
            hide(pages.getChildByName("rightLine"));
            var center:Number = titleField.x + titleField.width*.5;
            var half:Number = Math.max((oldRight-oldLeft)*.5,titleField.textWidth*.5+12.5);
            pages.Selector_Left.x = center-half;
            pages.Selector_Right.x = center+half;
            var g:Graphics = repairLines.graphics;
            g.clear();
            g.lineStyle(3,0xffffff,1,false,"none");
            g.moveTo(pages.LeftBorder.x,pages.LeftBorder.y);
            g.lineTo(pages.Selector_Left.x,pages.LeftBorder.y);
            g.moveTo(pages.Selector_Right.x,pages.RightBorder.y);
            g.lineTo(pages.RightBorder.x,pages.RightBorder.y);
        }

        private function hide(clip:Object,maskAlpha:Boolean=false):void {
            if (!clip) return;
            var saved:Object = null;
            for each (var h:Object in hidden) if (h.clip === clip) { saved = h; break; }
            if (!saved) hidden.push({clip:clip, was:clip.visible, maskAlpha:maskAlpha, alpha:clip.alpha});
            if (maskAlpha) clip.alpha = 0;
            clip.visible = false;
        }

        private static function raiseFavorites(page:Object):void {
            if (!page || !("ModalFadeRect_mc" in page)) return;
            var modal:Object = page.ModalFadeRect_mc;
            if (!modal || !modal.visible || !modal.parent) return;
            var parentLayer:Object = modal.parent;
            var top:int = parentLayer.numChildren - 1;
            if (parentLayer.getChildAt(top) === modal) return;
            for (var i:int = 0; i < modal.numChildren; ++i) {
                var child:Object = modal.getChildAt(i);
                if ("Cross_mc" in child && child.Cross_mc) {
                    parentLayer.setChildIndex(modal,top);
                    return;
                }
            }
        }

        public static function update(code:Object,list:Object,head:Object,layer:Object,m:Object,page:Object,rootMenu:Object,search:TextField,rows:Object,drawIcon:Function,decorate:Function):void {
            try {
                raiseFavorites(page);
                var data:Object = code.inlineTab && code.inlineTab.juryModel ? code.inlineTab.juryModel : null;
                if (!data || !head || !head.parent || !m || !list || !list.numListItems) { reset(); return; }
                if (!panel || panel.parent !== head.parent) {
                    reset();
                    panel = new CSFJuryPanel();
                    panel.mouseEnabled = panel.mouseChildren = false;
                    panel.owner = page;
                    panel.menu = rootMenu;
                    head.parent.addChild(panel);
                }
                panel.draw(data,list,head,layer,m,search,code.inlineTab.target,rows,drawIcon,decorate);
            } catch (e:Error) { reset(); }
        }

        private function label(text:String,xp:Number,yp:Number,w:Number,size:Number,color:uint=0xffffff,align:String="left",wrap:Boolean=false,strong:Boolean=false):void {
            var f:TextField;
            if (used == fields.length) {
                f = new TextField();
                f.selectable = f.mouseEnabled = false;
                fields.push(f);
                addChild(f);
            } else f = fields[used];
            used++;
            f.visible = true;
            f.x = xp; f.y = yp; f.width = w;
            f.embedFonts = metrics.embed;
            f.wordWrap = f.multiline = wrap;
            f.height = size * (wrap ? 6 : 1.65) + 4;
            var fmt:TextFormat = new TextFormat(strong ? "$MAIN_Font_Bold" : metrics.font,size,color,strong);
            fmt.align = align;
            f.defaultTextFormat = fmt;
            f.text = text;
            if (!wrap && f.textWidth > w-5) {
                fmt.size = Math.max(size*.64,Math.floor(size*(w-5)/f.textWidth));
                f.setTextFormat(fmt);
            }
        }

        private function paint(xp:Number,yp:Number,sx:Number=1,sy:Number=1):Graphics {
            var shape:Shape;
            if (shapeCount == shapes.length) {
                shape = new Shape();
                addChild(shape);
                shapes.push(shape);
            } else shape = shapes[shapeCount];
            shapeCount++;
            shape.scaleX = sx;
            shape.scaleY = sy;
            shape.x = xp;
            shape.y = yp;
            shape.visible = true;
            shape.graphics.clear();
            return shape.graphics;
        }

        private function bar(xp:Number,yp:Number,w:Number,h:Number,v:Number,c:uint,marker:Number=-1,preview:Number=-1):void {
            var sx:Number = w/136, sy:Number = h/22;
            w = 136;
            h = 22;
            var g:Graphics = paint(xp,yp,sx,sy);
            g.lineStyle(.5,c);
            g.beginFill(c == ink ? 0x333333 : ink,1);
            g.drawRect(0,0,w,h);
            g.endFill();
            var span:Number = w-6, right:Number = w-3, bottom:Number = h-3;
            var left:Number = right-span*Math.min(1,Math.max(0,v));
            var center:Number = 3+span*(1-marker);
            var d:Number = Math.min((h-6)/3,center-3,right-center);
            g = paint(xp,yp,sx,sy);
            if (preview > v && v < 1) {
                var start:Number = right-span*Math.min(1,preview);
                g.beginFill(c,.28);
                g.drawRect(start,3,left-start,h-6);
                g.endFill();
            }
            if (v <= 0) {
                g.lineStyle(1,c);
                g.moveTo(3,bottom);
                g.lineTo(right,3);
                return;
            }
            g.beginFill(c,c == ink ? .55 : 1);
            if (v <= 1 && d > 0 && left < center+d) {
                var points:Array = [center+d,Math.max(left,center),Math.max(left,center-d),left];
                g.moveTo(right,3);
                for each (var xPos:Number in points) g.lineTo(xPos,3+Math.max(0,d-Math.abs(xPos-center)));
                for (var i:int=points.length-1;i>=0;i--) {
                    xPos = points[i];
                    g.lineTo(xPos,bottom-Math.max(0,d-Math.abs(xPos-center)));
                }
                g.lineTo(right,bottom);
                g.lineTo(right,3);
            } else g.drawRect(left,3,right-left,h-6);
            g.endFill();
            if (v > 1) {
                var extra:Number = span*Math.min(1,v-1);
                g.beginFill(c == ink ? ink : 0xffffff);
                g.drawRect(right-extra,h/2-2,extra,4);
                g.endFill();
            }
        }

        private var cards:Sprite = new Sprite();
        private var entries:Array = [];
        private var template:Object;

        private function displayApparel(event:Event):void {
            if (!model || !model.previewApparel || !stage) return;
            if ("PaperDoll_mc" in owner) hide(owner.PaperDoll_mc,true);
            model.previewApparel();
        }

        private function inventoryEntry():Object {
            var card:Object = owner.ItemCard_mc;
            if (!card) return null;
            for (var i:int=0;i<card.numChildren;i++) {
                var child:Object = card.getChildAt(i);
                if (("Label_tf" in child) && ("Value_tf" in child) && child.Label_tf && child.Value_tf &&
                    child.Label_tf.text.length && child.Value_tf.text.length && child.Value_tf.visible && child.Value_tf.text.match(/^[0-9.,]+$/))
                    return child;
            }
            return null;
        }

        private function cardEntry(index:int,title:String,value:String,xp:Number,yp:Number,w:Number,h:Number):Boolean {
            try {
                if (!cards.parent) addChildAt(cards,0);
                if (!entries[index]) {
                    var domain:Object = owner.loaderInfo.applicationDomain;
                    var name:String = "ItemCard_StandardEntry";
                    var entryClass:Class = (domain.hasDefinition(name) ? domain.getDefinition(name) : getDefinitionByName(name)) as Class;
                    entries[index] = new entryClass();
                    cards.addChild(entries[index]);
                }
                var entry:Object = entries[index];
                entry.visible = false;
                entry.PopulateEntry({text:title,value:value});
                if (entry.Comparison_mc) entry.Comparison_mc.visible = false;
                entry.Value_tf.visible = value.length > 0;
                if (template) {
                    entry.Label_tf.setTextFormat(template.Label_tf.getTextFormat(0,1));
                }
                if (value.length) {
                    var numeric:TextFormat = template ? template.Value_tf.getTextFormat(0,1) : entry.Value_tf.getTextFormat();
                    numeric.font = "$MAIN_Font_Bold";
                    numeric.bold = true;
                    numeric.size = 28;
                    numeric.kerning = true;
                    entry.Value_tf.defaultTextFormat = numeric;
                    entry.Value_tf.setTextFormat(numeric);
                }
                var bounds:Object = entry.Label_tf.getBounds(entry);
                var right:Number = entry.Value_tf.getBounds(entry).right;
                if (!(right > 0 && bounds.height > 0)) return false;
                entry.scaleX = w/238;
                entry.scaleY = h/31;
                if (template) {
                    var ref:Object = template.Label_tf.getBounds(this);
                    var sourceBounds:Object = template.Label_tf.getBounds(template);
                    if (ref.height > 0 && sourceBounds.height > 0)
                        entry.scaleY = ref.height/sourceBounds.height*(h/31)/entry.scaleX;
                }
                entry.x = xp;
                entry.y = yp+h*.5-(bounds.y+bounds.height*.5)*entry.scaleY;
                entry.visible = true;
                return true;
            } catch (e:Error) {
                if (entries[index]) entries[index].visible = false;
            }
            return false;
        }

        private var typedCards:Array = [];

        private function typedCard(side:int,parts:Array,xp:Number,yp:Number,w:Number,height:Number,pitch:Number):void {
            var entry:Object = typedCards[side];
            try {
                if (!entry) {
                    var domain:Object = owner.loaderInfo.applicationDomain;
                    var name:String = "Components.ItemCard_MultiEntry";
                    var cls:Class = (domain.hasDefinition(name) ? domain.getDefinition(name) : getDefinitionByName(name)) as Class;
                    entry = new cls();
                    typedCards[side] = entry;
                    cards.addChild(entry as Sprite);
                }
                var displayParts:Array = [];
                for each (var part:Object in parts) {
                    // The native weapon card skips zero values. Keep matching rows on both sides.
                    displayParts.push({text:model.statLabel,damageType:part.damageType,value:Math.max(1,part.value)});
                }
                entry.PopulateMultiEntry(displayParts,model.statLabel);
                var holder:Object = entry.EntryHolder_mc;
                if (holder.numChildren != parts.length) throw new Error("typed rows");
                entry.scaleX = w/238;
                entry.scaleY = height/31;
                entry.x = xp-entry.Background_mc.getBounds(entry).left*entry.scaleX;
                entry.y = yp;
                entry.Background_mc.height = (height+(parts.length-1)*pitch)/entry.scaleY;
                for (var j:int=0;j<parts.length;j++) {
                    var child:Object = holder.getChildAt(j);
                    child.y = j*pitch/entry.scaleY;
                    if (!parts[j].value) child.PopulateEntry(parts[j]);
                    if (child.Comparison_mc) child.Comparison_mc.visible = false;
                }
                entry.visible = true;
            } catch (e:Error) {
                if (entry) entry.visible = false;
                var names:Array = model.cnd == "耐久" ? ["","物理抗性","毒素抗性","火焰抗性","能量抗性","冰冻抗性","辐射抗性"] : ["","Physical","Poison","Fire","Energy","Cryo","Radiation"];
                if (model.statLabel == "$dmg" && model.cnd == "耐久")
                    names = ["","物理伤害","毒素伤害","火焰伤害","能量伤害","冰冻伤害","辐射伤害"];
                for (var n:int=0;n<parts.length;n++) {
                    label(names[parts[n].damageType],xp+w*.025,yp+n*pitch,w*.64,height*.82);
                    label(String(parts[n].value),xp+w*.65,yp+n*pitch,w*.32,height*.82,ink,"right",false,true);
                }
            }
        }

        private function preview(xp:Number,bottom:Number,w:Number,h:Number,row:Object):void {
            template = inventoryEntry();
            if (template) {
                var origin:Point = globalToLocal(template.localToGlobal(new Point(0,0)));
                var end:Point = globalToLocal(template.localToGlobal(new Point(238,0)));
                if (Math.abs(origin.x-xp)<h && Math.abs(end.x-origin.x-w)<h) {
                    xp = origin.x;
                    w = end.x-origin.x;
                }
            }
            var pitch:Number = w*35.5/238, gap:Number = h*.62, height:Number = w*31/238;
            var groups:Array = [[],[]];
            for each (var oldCard:Object in typedCards) if (oldCard) oldCard.visible = false;
            for (var t:int=1;t<=6;t++) {
                var key:String = "type"+t;
                if (!(model[key]>0 || row[key]>0)) continue;
                var delta:int = row[key]-model[key];
                groups[0].push({text:model.statLabel,damageType:t,value:model[key],difference:-delta});
                groups[1].push({text:model.statLabel,damageType:t,value:row[key],difference:delta});
            }
            var count:int = groups[0].length;
            var ratio:Number = Math.min(1,4/(2+count));
            pitch *= ratio;
            height *= ratio;
            var top:Number = bottom-(3+2*count)*pitch-height-gap;
            var chinese:Boolean = model.cnd == "耐久";
            var titles:Array = [chinese ? "状况" : "CND",model.statLabel,model.price];
            var before:Array = [model.before,0,model.value];
            var after:Array = [row.after,0,row.value];
            for (var i:int=0;i<6;i++) {
                var k:int = i%3;
                var side:int = i<3 ? 0 : 1;
                var yPos:Number = top+(side*(2+count)+(k==2 ? 1+count : k))*pitch+side*gap;
                if (k==1) {
                    if (entries[i]) entries[i].visible = false;
                    if (!count) continue;
                    graphics.beginFill(0x292929);
                    graphics.drawRect(xp,yPos,w*.68,height+(count-1)*pitch);
                    for (var j:int=0;j<count;j++) {
                        graphics.drawRect(xp+w*.695,yPos+j*pitch,w*.305,height);
                        var gain:int = groups[1][j].difference;
                        if (side && gain) label((gain>0?"+":"")+gain,xp+w+h*.12,yPos+j*pitch+h*.1*ratio,h*2,h*.5*ratio);
                    }
                    graphics.endFill();
                    typedCard(side,groups[side],xp,yPos,w,height,pitch);
                    continue;
                }
                var val:Number = i<3 ? before[k] : after[k];
                var text:String = k==0 ? "" : String(val);
                var nativeRow:Boolean = cardEntry(i,k==0 ? "$ItemInfo_CND" : titles[k],text,xp,yPos,w,height);
                graphics.beginFill(nativeRow ? 0x292929 : 0x404040);
                graphics.drawRect(xp,yPos,w,height);
                graphics.endFill();
                if (!nativeRow) {
                    label(titles[k],xp+w*.025,yPos,w*.64,h*.68*ratio);
                    if (k!=0) label(text,xp+w*.65,yPos,w*.32,h*.68*ratio,ink,"right",false,true);
                }
                if (k==0) {
                    var bw:Number = w*.57, bh:Number = bw*22/136*ratio;
                    bar(xp+w*.974-bw,yPos+(height-bh)/2,bw,bh,val,ink,model.marker);
                }
                if (i>=3) {
                    var diff:int = k==0 ? Math.round(val*100)-Math.round(before[k]*100) : val-before[k];
                    if (diff) label((diff>0?"+":"")+diff+(k==0?"%":""),xp+w+h*.12,yPos+h*.1*ratio,h*2,h*.5*ratio);
                }
            }
            var size:Number = w*13/238;
            var arrow:Graphics = paint(xp+(w-size)/2,top+(1+count)*pitch+height+(pitch-height+gap-size)/2);
            arrow.beginFill(ink);
            arrow.moveTo(0,0);
            arrow.lineTo(size/2,size);
            arrow.lineTo(size,0);
            arrow.lineTo(0,0);
            arrow.endFill();
        }

        private function draw(data:Object,list:Object,head:Object,layer:Object,m:Object,search:TextField,target:Object,rows:Object,drawIcon:Function,decorate:Function):void {
            x = head.x; y = head.y; scaleX = scaleY = m.unit;
            head.graphics.clear();
            for (var n:int=0;n<head.numChildren;n++) {
                var child:Object = head.getChildAt(n);
                if (child !== search) child.visible = false;
            }
            if (search && search.visible) {
                search.width = (m.right-m.left)*.48;
                head.graphics.beginFill(0,0);
                head.graphics.drawRect(search.x,search.y,search.width,search.height);
                head.graphics.endFill();
            }
            navigation(data);
            if ("ItemCard_mc" in owner) hide(owner.ItemCard_mc);
            if (data.previewApparel) {
                if ("PaperDoll_mc" in owner) hide(owner.PaperDoll_mc,true);
                if (!hasEventListener(Event.ENTER_FRAME)) addEventListener(Event.ENTER_FRAME,displayApparel);
            }
            var first:Object = list.GetClipByIndex(0);
            if (!first) return;
            var rendered:Boolean = targetRow(data,m,target,rows,drawIcon,decorate,first);
            var selected:Object = list.selectedEntry;
            var row:Object = selected ? data["r"+selected.FusionRowId] : null;
            var key:String = String(rendered)+":"+Boolean(targetClip)+":"+list.entryList.length+":"+(selected ? selected.FusionRowId : 0)+":"+list.selectedIndex+":"+first.itemIndex+":"+list.numListItems+":"+m.right;
            if (model === data && last == key && metrics === m) return;
            if (model !== data) {
                try {
                    var hints:Object = owner.buttonHintDataV.concat();
                    for (var k:int=hints.length-1;k>=0;k--) {
                        var caption:String = String(hints[k].ButtonText);
                        if (caption != data.apply && caption != data.back) hints.splice(k,1);
                    }
                    if (hints.length) menu.ButtonHintBar_mc.SetButtonHintData(hints);
                } catch (e:Error) {}
            }
            model = data; metrics = m; last = key;
            used = 0; shapeCount = 0; graphics.clear();
            var h:Number = m.height, w:Number = m.right-m.left, l:Number = 0;
            var sz:Number = m.size*.76, rx:Number = l+w*1.107, rw:Number = w*.518;
            var top:Number = -h*2.04;
            var nameX:Number = h*.65 + (rendered ? m.icon+m.gap : 0);
            var bw:Number = w*.296, bh:Number = bw*22/136, bx:Number = w*1.022-bw;
            var offset:Number = (h-bh)/2;
            if (!targetClip) label(data.title,nameX,top,bx-m.gap-nameX,m.size);
            bar(bx,top+offset,bw,bh,data.before,ink,data.marker);
            var levelWidth:Number = rw+w*.09;
            var levelRight:Number = rx+levelWidth;
            if (pageStrip) {
                var inset:Number = pageStrip.Selector_Left.x-pageStrip.LeftBorder.x;
                levelRight = globalToLocal(pageStrip.localToGlobal(new Point(pageStrip.RightBorder.x-inset,0))).x;
            }
            label(data.limit,levelRight-levelWidth,-h*3.42,levelWidth,sz,ink,"right");
            if (!search || !search.visible) label(data.item,h*.65,-h*.8,w*.47,m.headingSize);
            label(data.cnd,bx,-h*.82,bw,m.headingSize,ink,"center");
            for (var i:int=0;i<list.numListItems;i++) {
                var clip:Object = list.GetClipByIndex(i);
                if (!clip || !clip.visible || clip.itemIndex<0) continue;
                var entry:Object = list.entryList[clip.itemIndex];
                if (!entry) continue;
                var info:Object = data["r"+entry.FusionRowId];
                if (!info) continue;
                var pos:Point = globalToLocal(clip.localToGlobal(new Point(0,m.top)));
                var color:uint=entry === selected ? 0 : ink;
                var by:Number = pos.y+offset;
                if (info.condition>=0) bar(bx,by,bw,bh,info.condition,color,info.marker);
                else bar(bx,by,bw,bh,data.before,color,data.marker,info.after);
            }
            cards.visible = row != null;
            if (row) {
                preview(rx,h*10.6,rw,h,row);
                if (data.warning) label(data.warning,l,h*1.6,w,sz,ink,"left",true);
            }
            for (i=shapeCount;i<shapes.length;i++) shapes[i].visible=false;
            for (i=used;i<fields.length;i++) fields[i].visible=false;
        }
    }
}
