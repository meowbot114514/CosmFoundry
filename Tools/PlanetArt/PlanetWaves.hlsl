// A pair of travelling wave trains plus rock and soil micro-relief.
// Use the surface gradient in screen derivatives to avoid a pole tangent seam.
float3 p=float3(Planar,HeightMask.x);
float3 n=normalize(Parameters.TangentToWorld[2]);
float px=max(length(ddx(p)),length(ddy(p)));
// Above 1.4 metres per pixel the dry detail is completely filtered.
float wet=smoothstep(.4,.8,HeightMask.y)*(1-smoothstep(.2,.5,Tint.r));
float3 gx=ddx(Parameters.WorldPosition_CamRelative),gy=ddy(Parameters.WorldPosition_CamRelative);
p=frac(p/4096.0)*4096.0;

float height=0;
[branch] if (wet>0 && px<12)
{
    float s=sin(dot(p,round(float3(.19,.33,.41)*651.89865)*.001533980788)+Wave);
    height=wet*.15*s;
    if (px<4)
    {
        float r=cos(dot(p,round(float3(.78,-.56,.37)*651.89865)*.001533980788)-2*Wave);
        height+=wet*.044*r*(1-smoothstep(1,4,px));
    }
}
[branch] if (wet<1 && px<1.4)
{
    float micro=sin(dot(p,round(float3(1.3,2.1,-1.7)*651.89865)*.001533980788))*cos(dot(p,round(float3(.37,-.22,.57)*651.89865)*.001533980788));
    height+=(1-wet)*.022*micro*(1-smoothstep(.2,1.4,px));
}
float hx=ddx(height), hy=ddy(height);
[branch] if (!(px<12) || (wet <= 0 && px >= 1.4)) return n;
float3 a=cross(gy,n),b=cross(n,gx);
float det=dot(gx,a);
float3 grad=(a*hx+b*hy)*100*sign(det)/max(abs(det),1e-6);
return normalize(n-grad*(1-smoothstep(3,12,px)));
