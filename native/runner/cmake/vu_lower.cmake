include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")

# Full-lane (dest 0xF) loads and moves write the 16-byte register directly
# instead of staging through tmp[4] and applyDest. Register 0 stays on applyDest
# (VF0 discard trace). Stores are left on
# queueStore: it defers writes through m_storePipeline, so a direct write
# would change when the store becomes visible.
function(drakengard_prepare_vu_lower upstream_root output)
    set(path "${upstream_root}/ps2xRuntime/src/lib/vu/ps2_vu1_lower.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" lower)
    # Upstream is CRLF; normalize so the LF anchors below match.
    string(REPLACE "\r\n" "\n" lower "${lower}")
    drakengard_replace_pinned(lower
        [=[            float tmp[4];
            std::memcpy(tmp, vuData + addr, 16);
            applyDest(m_state.vf[it], tmp, dest);
        }
        return;
    }
    case 0x01:]=]
        [=[            if (dest == 0xFu && it != 0u)
                std::memcpy(m_state.vf[it], vuData + addr, 16);
            else
            {
                float tmp[4];
                std::memcpy(tmp, vuData + addr, 16);
                applyDest(m_state.vf[it], tmp, dest);
            }
        }
        return;
    }
    case 0x01:]=]
        "lower VU LQ full-lane fast path")
    drakengard_replace_pinned(lower
        [=[                    float tmp[4];
                    std::memcpy(tmp, vuData + addr, 16);
                    applyDest(m_state.vf[vfT], tmp, dest);
                }
                if (viS != 0)]=]
        [=[                    if (dest == 0xFu && vfT != 0u)
                        std::memcpy(m_state.vf[vfT], vuData + addr, 16);
                    else
                    {
                        float tmp[4];
                        std::memcpy(tmp, vuData + addr, 16);
                        applyDest(m_state.vf[vfT], tmp, dest);
                    }
                }
                if (viS != 0)]=]
        "lower VU LQI full-lane fast path")
    drakengard_replace_pinned(lower
        [=[                float tmp[4];
                std::memcpy(tmp, m_state.vf[vfS], 16);
                applyDest(m_state.vf[vfT], tmp, dest);
                return;]=]
        [=[                if (dest == 0xFu && vfT != 0u)
                {
                    // memmove: vfT and vfS may alias.
                    std::memmove(m_state.vf[vfT], m_state.vf[vfS], 16);
                    return;
                }
                float tmp[4];
                std::memcpy(tmp, m_state.vf[vfS], 16);
                applyDest(m_state.vf[vfT], tmp, dest);
                return;]=]
        "lower VU MOVE full-lane fast path")
    file(CONFIGURE OUTPUT "${output}" CONTENT "${lower}" @ONLY)
endfunction()
