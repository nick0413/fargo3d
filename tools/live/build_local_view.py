#!/usr/bin/env python3
"""Adapt the existing local viewer bundle when the Node build tools are unavailable.

The source of truth is web/src; this deterministic adapter targets the previously built
local bundle and fails if its expected structure differs. Output is a scratch directory.
"""
from pathlib import Path
import argparse
import re
import shutil

parser = argparse.ArgumentParser()
parser.add_argument('--source', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()
html = (args.source / 'index.html').read_text()
match = re.search(r'src="\./(assets/[^" ]+\.js)"', html)
if not match:
    raise SystemExit('Cannot identify the original viewer bundle')
asset = match.group(1)
js = (args.source / asset).read_text()

def replace(old, new):
    global js
    count = js.count(old)
    if count != 1:
        raise SystemExit(f'Expected one occurrence, found {count}: {old[:100]}')
    js = js.replace(old, new)

replace('function UN(e){const t=new DataView(e),',
        'function UN(e){if(e.byteLength<80)throw Error("incomplete frame header");const version=new DataView(e).getUint16(4,!0);if(version!==1&&version!==2&&version!==3)throw Error("unsupported frame version");const t=new DataView(e),')
replace('const C=80+x*56,E=s*c,R=[];for(let S=0;S<m;S++)',
        'const C=80+x*56,E=s*c,R=[];if(version===2&&m!==6||version===3&&m!==12||b!==E*m*4||e.byteLength!==C+b)throw Error("invalid frame length or fields");for(let S=0;S<m;S++)')
replace('M.push({x:t.getFloat64(L,!0),y:t.getFloat64(L+8,!0),m:t.getFloat64(L+48,!0)})',
        'M.push({x:t.getFloat64(L,!0),y:t.getFloat64(L+8,!0),z:t.getFloat64(L+16,!0),vx:t.getFloat64(L+24,!0),vy:t.getFloat64(L+32,!0),vz:t.getFloat64(L+40,!0),m:t.getFloat64(L+48,!0)})')
replace('return{flags:i,fid:l,dropped:u,nx:s,ny:c,nz:d,nfields:m,t:h,theta:v,omega:g,dt:w,planets:M,fields:R,payload:b}',
        'return{version,flags:i,fid:l,dropped:u,nx:s,ny:c,nz:d,nfields:m,t:h,theta:v,omega:g,dt:w,planets:M,fields:R,payload:b}')
replace('function Lp(e){const t=Math.max(0,Math.min(.9999,e))*(ys.length-1),n=Math.floor(t),i=t-n,l=ys[n],u=ys[n+1]||ys[n];',
        'const FARGO_DUST_STOPS=[[68,1,84],[72,40,120],[62,74,137],[49,104,142],[38,130,142],[31,158,137],[53,183,121],[109,205,89],[180,222,44],[253,231,37]];function Lp(e,dust=false){const stops=dust?FARGO_DUST_STOPS:ys,t=Math.max(0,Math.min(.9999,e))*(stops.length-1),n=Math.floor(t),i=t-n,l=stops[n],u=stops[n+1]||stops[n];')
replace('function BN(){if(_h)return _h;const e=new Uint32Array(256);for(let t=0;t<256;t++){const n=Lp(t/255).map(i=>Math.round(i));e[t]=255<<24|n[2]<<16|n[1]<<8|n[0]}return _h=e,e}',
        'function BN(dust=false){if(!_h)_h=[];if(_h[+dust])return _h[+dust];const e=new Uint32Array(256);for(let t=0;t<256;t++){const n=Lp(t/255,dust).map(i=>Math.round(i));e[t]=255<<24|n[2]<<16|n[1]<<8|n[0]}return _h[+dust]=e,e}')
replace('g=WN(i,l,d,m),w=BN();', 'g=WN(i,l,d,m),w=BN(n.field>=3);')
replace('function VN(e,t){const n=e.canvas.width', 'function VN(e,t,dust=false){const n=e.canvas.width')
replace('const m=Lp(d/10).map(h=>Math.round(h))', 'const m=Lp(d/10,dust).map(h=>Math.round(h))')
replace('lt&&VN(lt,oe.current)', 'lt&&VN(lt,oe.current,X.current.fieldIdx>=3)')
replace('const u=new Uint8Array(256*4);for(let v=0;v<256;v++){const g=Lp(v/255);u[v*4]=g[0],u[v*4+1]=g[1],u[v*4+2]=g[2],u[v*4+3]=255}',
        'const palettes=[false,true].map(dust=>{const u=new Uint8Array(256*4);for(let v=0;v<256;v++){const g=Lp(v/255,dust);u[v*4]=g[0],u[v*4+1]=g[1],u[v*4+2]=g[2],u[v*4+3]=255}return u}),u=palettes[0];let activePalette=0;')
replace('return{draw(v,g,w,x){const b=v.fields[Math.min(x,v.nfields-1)];b&&(',
        'return{draw(v,g,w,x){const b=v.fields[Math.min(x,v.nfields-1)],nextPalette=x>=3?1:0;if(nextPalette!==activePalette){t.activeTexture(t.TEXTURE1);t.bindTexture(t.TEXTURE_2D,s);t.texSubImage2D(t.TEXTURE_2D,0,0,0,256,1,t.RGBA,t.UNSIGNED_BYTE,palettes[nextPalette]);activePalette=nextPalette}b&&(')
replace('function XN(e){const t=e.nx,n=e.ny,i=e.fields[0]',
        'function XN(e,a=0){const t=e.nx,n=e.ny,i=e.fields[a>=3?a:0]')
replace('I.current=It,j(XN(he))', 'I.current=It,j(XN(he,X.current.fieldIdx))')
replace('Te.useEffect(()=>{re()},[M,x,A,E,S,re])',
        'Te.useEffect(()=>{I.current=0;re()},[M,x,A,E,S,re])')
replace('he.t*he.omega/(2*Math.PI)', 'he.t*(he.version>=2?1:he.omega)/(2*Math.PI)')
replace('Se.t*Se.omega/(2*Math.PI)', 'Se.t*(Se.version>=2?1:Se.omega)/(2*Math.PI)')
replace('*Se.omega/(2*Math.PI)),W.current=', '*(Se.version>=2?1:Se.omega)/(2*Math.PI)),W.current=')
replace('label:"orbit",value:Me.orbit.toFixed(2)',
        'label:z.current?.version>=2?"reference orbit":"orbit",value:Me.orbit.toFixed(2)')
replace('if(!(Ie.orbit_first!=null&&Ie.orbit_last!=null&&lt>=Ie.orbit_first&&lt<=Ie.orbit_last)){c(!1)',
        'if(!(Ie.orbit_first!=null&&Ie.orbit_last!=null&&lt>=Ie.orbit_first&&lt<=Ie.orbit_last)){if(z.current?.version>=2)return;c(!1)')
replace('me.jsx("option",{value:"0",children:"field: density"}),me.jsx("option",{value:"1",children:"field: vx"}),me.jsx("option",{value:"2",children:"field: vy"})',
        'me.jsx("option",{value:"0",children:"gas density"}),me.jsx("option",{value:"3",disabled:(z.current?.nfields??0)<6,children:"dust 1 density · St 0.1"}),me.jsx("option",{value:"4",disabled:(z.current?.nfields??0)<6,children:"dust 2 density · St 1"}),me.jsx("option",{value:"5",disabled:(z.current?.nfields??0)<6,children:"dust 3 density · St 10"})')
replace('me.jsxs("div",{className:"mt-2 flex flex-wrap items-center gap-2",children:[me.jsx("button",{className:dr(E)',
        'me.jsx("p",{className:"mt-2 text-xs text-slate-400",children:"Gas uses the original warm palette; dust uses purple to yellow. Each field is scaled independently; the colour bar shows its values."}),me.jsxs("div",{className:"mt-2 flex flex-wrap items-center gap-2",children:[me.jsx("button",{className:dr(E)')
replace('[V,D]=Te.useState("webgl"),W=', '[V,D]=Te.useState("webgl"),[FARGO_orbits,FARGO_setOrbits]=Te.useState(!1),W=')
replace('arrows:E,grid:S}},[M,x,A,E,S])', 'arrows:E,grid:S,orbits:FARGO_orbits}},[M,x,A,E,S,FARGO_orbits])')
replace('showGrid:X.current.grid}', 'showGrid:X.current.grid,field:X.current.fieldIdx,orbits:X.current.orbits}')
replace('[M,x,A,E,S,re])', '[M,x,A,E,S,FARGO_orbits,re])')
replace('me.jsx("button",{className:dr(S),onClick:()=>L(!S),children:"grid"})',
        'me.jsx("button",{className:dr(S),onClick:()=>L(!S),children:"grid"}),me.jsx("button",{className:dr(FARGO_orbits),onClick:()=>FARGO_setOrbits(!FARGO_orbits),title:"Instantaneous two-body osculating ellipses, not recorded paths",children:"orbits"})')
replace('me.jsx(vs,{children:me.jsx(tA,{data:F})})',
        'FARGO_orbits&&me.jsx("p",{className:"text-xs text-slate-400",children:"Dashed lines show instantaneous two-body orbit estimates, not recorded paths."}),E&&A>=3&&(z.current?.version??1)<3&&me.jsx("p",{className:"text-xs text-amber-300",children:"Restart the simulation to enable dust flow arrows."}),me.jsx(vs,{children:me.jsx(tA,{data:F})})')
replace('n.arrows&&t.nfields>=3){const N=t.fields[1],F=t.fields[2]',
        'n.arrows&&t.nfields>=3&&(n.field<3||t.version>=3)){const vi=n.field>=3?6+2*(n.field-3):1,N=t.fields[vi],F=t.fields[vi+1]')
replace('n.arrows&&t.nfields>=3){const x=t.fields[1],b=t.fields[2]',
        'n.arrows&&t.nfields>=3&&(n.field<3||t.version>=3)){const vi=n.field>=3?6+2*(n.field-3):1,x=t.fields[vi],b=t.fields[vi+1]')
replace('z=N[D*d+K]-j[D],oe=F[D*d+K]', 'z=F[D*d+K],oe=N[D*d+K]-j[D]')
replace('F=x[S*d+A]-M[S],j=b[S*d+A]', 'F=b[S*d+A],j=x[S*d+A]-M[S]')
replace('for(const N of t.planets){const F=Math.cos(R)', 'if(n.orbits)FARGO_drawOrbits(e,t,R,s,c,u);for(const N of t.planets){const F=Math.cos(R)')
replace('for(const x of t.planets){const b=Math.cos(h)', 'if(n.orbits)FARGO_drawOrbits(e,t,h,s,c,u);for(const x of t.planets){const b=Math.cos(h)')
replace('function XN(e,a=0){', '''function FARGO_drawOrbits(ctx,f,angle,cx,cy,scale){ctx.save();ctx.strokeStyle="rgba(255,255,255,0.65)";ctx.lineWidth=1;ctx.setLineDash([5,4]);const c=Math.cos(angle),s=Math.sin(angle);for(const p of f.planets){const r=Math.hypot(p.x,p.y),mu=1+p.m,h=p.x*p.vy-p.y*p.vx;if(!(r>0&&mu>0&&Math.abs(h)>1e-12))continue;const ex=p.vy*h/mu-p.x/r,ey=-p.vx*h/mu-p.y/r,e=Math.hypot(ex,ey),p0=h*h/mu;if(!Number.isFinite(e)||e>=1)continue;const peri=Math.atan2(ey,ex);ctx.beginPath();for(let i=0;i<=256;i++){const a=2*Math.PI*i/256,rr=p0/(1+e*Math.cos(a-peri)),x=rr*Math.cos(a),y=rr*Math.sin(a),px=cx+(c*x-s*y)*scale,py=cy-(s*x+c*y)*scale;i===0?ctx.moveTo(px,py):ctx.lineTo(px,py)}ctx.stroke()}ctx.restore()}function XN(e,a=0){''')
replace('me.jsx(qr,{label:"frames in buffer",value:(l==null?void 0:l.count)??0}),',
        'me.jsx(qr,{label:"frames in buffer",value:(l==null?void 0:l.count)??0}),me.jsx(qr,{label:"buffer storage",value:l?.buffer_field_dtype?`${l.buffer_field_dtype} · ${((l.buffer_bytes??0)/1048576).toFixed(1)} MiB`:"—"}),')
replace('function FARGO_drawOrbits(',
        'function FARGO_displayRotation(f,mode){if(mode==="inertial")return f.theta;const p=f.planets[0];return p&&Math.hypot(p.x,p.y)>0?-Math.atan2(p.y,p.x):0}function FARGO_drawOrbits(')
replace('n.frame==="inertial"?(e.save(),e.translate(s,c),e.rotate(-t.theta),e.translate(-s,-c),e.drawImage(Ao,0,0),e.restore()):e.drawImage(Ao,0,0);const R=n.frame==="inertial"?t.theta:0,',
        'FARGO_displayRotation(t,n.frame)!==0?(e.save(),e.translate(s,c),e.rotate(-FARGO_displayRotation(t,n.frame)),e.translate(-s,-c),e.drawImage(Ao,0,0),e.restore()):e.drawImage(Ao,0,0);const R=FARGO_displayRotation(t,n.frame),')
replace('h=n.frame==="inertial"?t.theta:0,', 'h=FARGO_displayRotation(t,n.frame),')
replace('g.frame==="inertial"?v.theta:0', 'FARGO_displayRotation(v,g.frame)')
replace('children:"frame: rotating"', 'children:"frame: planet-following"')

replace('e.arc(s+V*u,c-D*u,5,0,2*Math.PI),e.fillStyle="#fbbf24"', 'e.arc(s+V*u,c-D*u,5,0,2*Math.PI),e.fillStyle=FARGO_massColor(N.m)')
replace('e.arc(s+C*u,c-E*u,5,0,2*Math.PI),e.fillStyle="#fbbf24"', 'e.arc(s+C*u,c-E*u,5,0,2*Math.PI),e.fillStyle=FARGO_massColor(x.m)')
replace('function FARGO_drawOrbits(', 'function FARGO_massColor(m){const t=Math.max(0,Math.min(1,(Math.log10(Math.max(m,1e-9))+9)/6)),a=[35,211,238],b=[255,70,80];return `rgb(${a.map((v,i)=>Math.round(v+t*(b[i]-v))).join(",")})`}function FARGO_drawOrbits(')
replace('me.jsx("canvas",{ref:i,width:So,height:66,onClick:ue', 'me.jsxs("div",{className:"mt-1 px-1 text-xs text-slate-400", "aria-label":"Planet mass color scale",children:[me.jsx("div",{children:"Planet mass (stellar masses, logarithmic)"}),me.jsx("div",{style:{height:10,background:"linear-gradient(to right, rgb(35,211,238), rgb(255,70,80))"}}),me.jsxs("div",{className:"flex justify-between",children:[me.jsx("span",{children:"≤ 10⁻⁹"}),me.jsx("span",{children:"10⁻⁶"}),me.jsx("span",{children:"≥ 10⁻³"})]})]}),me.jsx("canvas",{ref:i,width:So,height:66,onClick:ue')

# Render menus in the page instead of depending on native Wayland popup windows.
replace('me.jsx("select",{className:ws,value:g,', 'me.jsx(FARGO_dropdown,{label:"Playback speed",className:ws,value:g,')
replace('me.jsxs("select",{className:ws,value:x,', 'me.jsxs(FARGO_dropdown,{label:"Colour scale",className:ws,value:x,')
replace('me.jsxs("select",{className:ws,value:M,', 'me.jsxs(FARGO_dropdown,{label:"Reference frame",className:ws,value:M,')
replace('me.jsxs("select",{className:ws,value:A,', 'me.jsxs(FARGO_dropdown,{label:"Density field",className:ws,value:A,')
replace('function FARGO_massColor(', """function FARGO_dropdown({value,children,onChange,className,label}){const ref=Te.useRef(null);Te.useEffect(()=>{const close=e=>{if(ref.current&&!ref.current.contains(e.target))ref.current.open=false};document.addEventListener('pointerdown',close);return()=>document.removeEventListener('pointerdown',close)},[]);const options=Te.Children.toArray(children),selected=options.find(o=>String(o.props.value)===String(value));return me.jsxs('details',{ref,className:'relative inline-block',onKeyDown:e=>{if(e.key==='Escape'){ref.current.open=false;ref.current.querySelector('summary')?.focus()}},children:[me.jsxs('summary',{'aria-label':label,className,style:{listStyle:'none',cursor:'pointer',whiteSpace:'nowrap'},children:[selected?.props.children,me.jsx('span',{'aria-hidden':true,children:' ▾'})]}),me.jsx('div',{role:'menu','aria-label':label,style:{position:'absolute',zIndex:100,top:'100%',left:0,minWidth:'100%',background:'#1e293b',border:'1px solid #475569',borderRadius:8,padding:4,boxShadow:'0 8px 20px #0009'},children:options.map(o=>me.jsx('button',{type:'button',role:'menuitemradio','aria-checked':String(o.props.value)===String(value),disabled:o.props.disabled,style:{display:'block',width:'100%',textAlign:'left',padding:'6px 8px',whiteSpace:'nowrap',color:o.props.disabled?'#64748b':'#e2e8f0',fontSize:12,cursor:o.props.disabled?'default':'pointer'},onClick:()=>{ref.current.open=false;onChange({target:{value:String(o.props.value)}})},children:o.props.children},String(o.props.value)))})]})}function FARGO_massColor(""")

args.output.mkdir(parents=True, exist_ok=True)
shutil.copytree(args.source / 'assets', args.output / 'assets', dirs_exist_ok=True)
(args.output / asset).write_text(js)
(args.output / 'index.html').write_text(html)
print(f'Updated original viewer written to {args.output}')
