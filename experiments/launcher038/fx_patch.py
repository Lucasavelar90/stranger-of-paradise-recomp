"""Apply the optional DSP to the exact NGS2 build used in the Android launcher."""
def patch(s,swap):
    s=swap(s,'#include "mix.h"','#include "mix.h"\n#include "ngs_fx.h"')
    s=swap(s,'    /* Sampler state */','    VoiceFx fx;\n    /* Sampler state */')
    s=swap(s,'static void voice_reset(Ngs2Voice *v) {','static void voice_reset(Ngs2Voice *v) {\n    fx_reset(&v->fx);')
    s=swap(s,'        if (ev == 0) { /* Play */','''        if (ev == 0) { /* Play */
            if (!v->playing || v->fx.env.release) fx_start(&v->fx.env);''')
    s=swap(s,'        } else if (ev == 1 || ev == 2) { /* Stop / StopImmediately */','''        } else if (ev == 1 || ev == 2) { /* Stop / StopImmediately */
            /* Only owned waveform storage can outlive a Stop. */
            if(ev==1 && v->playing && !v->paused && v->blk_head &&
               (v->blk_head->is_at9||v->blk_head->decoded_pcm) && fx_release(&v->fx.env))break;
            v->fx.peak=0;v->fx.env.gain=0;''')
    s=swap(s,'    case 0x20000000u: /* SubmixerSetup / ReverbSetup */',r'''    case 0x10000006u: { /* sampler envelope */
        if(sz>=24 && fx_enabled() && is_sampler_rack(v->rack_id)){
            int ok=fx_config_envelope(&v->fx.env,body);
            static int count;
            if(count<4){ count++;
                FxEnvelope *e=&v->fx.env;
                fprintf(stderr,"SOP FX envelope ok=%d forward=%u total=%u curve=%u frames=%u level=%.3f\n",
                    ok,e->attack,e->total,e->point[0].curve,e->point[0].duration,e->point[0].height);
            }
        }
        break;
    }
    case 0x1000000au: { /* Sampler filter, first slot. */
        if(sz>=48&&fx_enabled()&&is_sampler_rack(v->rack_id)){
            unsigned hz=g_sys[g_racks[v->rack_idx].sys_idx].sample_rate;
            if(fx_filter_set(&v->fx.filter,body,hz))break;
            unsigned type=fx_uint(body+8);
            static unsigned count;
            if(type && count<6){
                count++;
                fprintf(stderr,"SOP FX unsupported sampler filter type=%u slot=%u mask=%x fc=%.1f q=%.3f\n",
                    type,fx_uint(body),fx_uint(body+12),fx_float(body+16),fx_float(body+20));
            }
        }
        break;
    }
    case 0x40001500u: { /* custom gain 0 */
        if(sz>=40 && fx_enabled() && is_bus_rack(v->rack_id)){
            float g[8];memcpy(g,body,sizeof(g));int changed=0;
            for(unsigned c=0;c<8;c++){
                if(!isfinite(g[c])||fabsf(g[c])>8.f)return;
                changed|=g[c]!=1.f;
            }
            memcpy(v->fx.channel,g,sizeof(g));v->fx.gainSet=changed;
        }
        break;
    }
    case 0x40001b01u: { /* custom reverb 1 */
        if(sz>=96&&fx_enabled()&&is_bus_rack(v->rack_id)){
            unsigned hz=g_sys[g_racks[v->rack_idx].sys_idx].sample_rate;
            int ok=fx_room_set(&v->fx,body,hz);
            static int seen;
            if(seen<4 && ++seen)fprintf(stderr,"SOP FX room ok=%d wet=%.3f dry=%.3f decay=%.3f\n",
                ok,fx_float(body),fx_float(body+4),fx_float(body+20));
        }
        break;
    }
    case 0x30000002u: { /* Mastering LFE */
        if(sz>=16 && fx_enabled() && is_mastering_rack(v->rack_id)){
            unsigned hz=g_sys[g_racks[v->rack_idx].sys_idx].sample_rate;
            fx_lfe_set(&v->fx.lfe,fx_uint(body)?fx_uint(body+4):0,hz);
        }
        break;
    }
    case 0x20000000u: /* SubmixerSetup / ReverbSetup */''')
    s=swap(s,'            if (v->bus_buf_idx < 0) v->bus_buf_idx = alloc_bus_buf();','''            fx_reset(&v->fx);
            if (v->bus_buf_idx < 0) v->bus_buf_idx = alloc_bus_buf();''')
    s=swap(s,'            ss->state_flags = v->state_flags;','''            ss->state_flags = v->state_flags;
            if (fx_enabled() && v->state_flags && v->playing){
                ss->env_height = v->fx.env.total?v->fx.env.gain:1.f;
                ss->peak_height = v->fx.peak;
            }''')
    s=swap(s,'        sampler_render(v, tmp_out, grain, sys_rate);','''        sampler_render(v, tmp_out, grain, sys_rate);
        if(v->fx.filter.rate)fx_filter(&v->fx.filter,tmp_out,grain,v->fmt.num_ch);
        if(v->fx.env.total && fx_envelope(&v->fx.env,tmp_out,grain,v->fmt.num_ch)){
            v->playing=0;v->state_flags=0;voice_clear_blocks(v);
        }
        if(fx_enabled()){
            float peak=0.f;
            for(unsigned n=0;n<grain*v->fmt.num_ch;n++){
                float x=fabsf(tmp_out[n]);if(x>peak)peak=x;
            }
            v->fx.peak=peak;
        }''')
    s=swap(s,'        mix_into_bus(v, g_bus_bufs[v->bus_buf_idx], v->bus_ch, grain);','''        fx_bus(&v->fx,g_bus_bufs[v->bus_buf_idx],grain,v->bus_ch);
        mix_into_bus(v, g_bus_bufs[v->bus_buf_idx], v->bus_ch, grain);''')
    s=swap(s,'            mix_channels(g_bus_bufs[v->bus_buf_idx], v->bus_ch, mix_out, out_ch, grain, 1.0f);','''            fx_lowpass(&v->fx.lfe,g_bus_bufs[v->bus_buf_idx],grain,v->bus_ch);
            mix_channels(g_bus_bufs[v->bus_buf_idx], v->bus_ch, mix_out, out_ch, grain, 1.0f);''')
    return s
