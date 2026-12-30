// Shared by the visible shell and the surface shadow. Planet-fixed directions
// keep the field continuous through poles, map scaling and origin changes.
float3 d = normalize(float3(BodyXY, Relief.x) + float3(0,0,1e-7));
float cover = 0;
if (Weather > 0.0)
{
#if defined(COSM_GROUND)
    float mu = dot(Sun.rgb,d);
    d = normalize(d + (Sun.rgb-d*mu)*(.004/max(.12,mu)));
#endif
    float sn, cs;
    sincos(Phase, sn, cs);
    float3 u = float3(d.x*cs-d.y*sn, d.x*sn+d.y*cs, d.z);
    float latitude = abs(u.z);
    float front = sin(18*u.z + 2*sin(6*u.x+u.y) + 1.7*cos(5*u.y));
    float3 q = u*16 + 1.6*sin(8*u.yzx+2*u.zxy) + 0.55*cos(23*u.zxy);
    q += .26*sin(67*u.zxy+1.4*sin(36*u.yzx));
    q.z += 0.65*front;
    float f = 0, amp = 0.56;
    float pixel = max(length(ddx(q)), length(ddy(q)));
    // pixel grows monotonically. Once filtered out, every following octave
    // has exactly zero weight. Keep derivatives outside divergent flow.
    [loop] for(int i=0;i<6;i++)
    {
        if (pixel >= 1.2) break;
        float3 cell = floor(q), w = frac(q);
        w=w*w*(3-2*w);
        float k=dot(cell,float3(1,57,113));
        float4 offsets = k+float4(0,1,57,58);
        float4 v = lerp(frac(sin(offsets)*43758.5453),frac(sin(offsets+113)*43758.5453),w.z);
        float2 row = lerp(v.xy,v.zw,w.y);
        f += (lerp(row.x,row.y,w.x)-0.5)*amp*(1-smoothstep(.35,1.2,pixel));
        q = 2.08*q.yzx+float3(5.2,-3.1,7.4);
        pixel*=2.08;
        amp*=0.55;
    }
    float humid = .065*exp(-latitude*latitude*54) + .065*front - .075*exp(-100*pow(abs(latitude-.38),2));
    cover = Weather * smoothstep(.005,.28,f+humid);
}
