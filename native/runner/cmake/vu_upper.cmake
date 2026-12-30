include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")

function(drakengard_prepare_vu_upper upstream_root output)
    set(path "${upstream_root}/ps2xRuntime/src/lib/vu/ps2_vu1_upper.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" upper)
    string(REPLACE "\r\n" "\n" upper "${upper}")
    drakengard_replace_pinned(upper
        [=[    float normalizedVs[4];
    float normalizedVt[4];
    float normalizedAcc[4];
    for (uint32_t component = 0; component < 4u; ++component)
    {
        normalizedVs[component] = normalizeOperand(m_state.vf[fs][component]);
        normalizedVt[component] = normalizeOperand(m_state.vf[ft][component]);
        normalizedAcc[component] = normalizeOperand(m_state.acc[component]);
    }
    const float *vs = normalizedVs;
    const float *vt = normalizedVt;
    const float *acc = normalizedAcc;
    const float q = normalizeOperand(m_state.q);
    const float i = normalizeOperand(m_state.i);]=]
        [=[    const drakengard::VuUpperLanes vs{m_state.vf[fs]}, vt{m_state.vf[ft]}, acc{m_state.acc};
    const drakengard::VuUpperScalar q{m_state.q}, i{m_state.i};]=]
        "upper VU cached normalized source registers")
    drakengard_replace_pinned(upper "broadcast(vt, op & 3)" "vt[op & 3]" "upper VU broadcast lane")
    drakengard_replace_pinned(upper "broadcast(vt, specialOp & 3)" "vt[specialOp & 3]"
        "special upper VU broadcast lane")
    drakengard_replace_pinned(upper
        [=[        float bc = vt[op & 3];
        for (int c = 0; c < 4; c++)
            result[c] = (vs[c] > bc) ? vs[c] : bc;]=]
        [=[        for (int c = 0; c < 4; c++)
            result[c] = drakengard::vuMaxRaw(m_state.vf[fs][c], m_state.vf[ft][op & 3]);]=]
        "upper VU raw MAXbc")
    drakengard_replace_pinned(upper
        [=[        float bc = vt[op & 3];
        for (int c = 0; c < 4; c++)
            result[c] = (vs[c] < bc) ? vs[c] : bc;]=]
        [=[        for (int c = 0; c < 4; c++)
            result[c] = drakengard::vuMiniRaw(m_state.vf[fs][c], m_state.vf[ft][op & 3]);]=]
        "upper VU raw MINIbc")
    drakengard_replace_pinned(upper
        "            result[c] = (vs[c] > i) ? vs[c] : i;"
        "            result[c] = drakengard::vuMaxRaw(m_state.vf[fs][c], m_state.i);"
        "upper VU raw MAXi")
    drakengard_replace_pinned(upper
        "            result[c] = (vs[c] < i) ? vs[c] : i;"
        "            result[c] = drakengard::vuMiniRaw(m_state.vf[fs][c], m_state.i);"
        "upper VU raw MINIi")
    drakengard_replace_pinned(upper
        "            result[c] = (vs[c] > vt[c]) ? vs[c] : vt[c];"
        "            result[c] = drakengard::vuMaxRaw(m_state.vf[fs][c], m_state.vf[ft][c]);"
        "upper VU raw MAX")
    drakengard_replace_pinned(upper
        "            result[c] = (vs[c] < vt[c]) ? vs[c] : vt[c];"
        "            result[c] = drakengard::vuMiniRaw(m_state.vf[fs][c], m_state.vf[ft][c]);"
        "upper VU raw MINI")
    drakengard_replace_pinned(upper
        "                result[c] = std::fabs(vs[c]);"
        "                result[c] = drakengard::vuAbsRaw(m_state.vf[fs][c]);"
        "upper VU raw ABS")
    file(CONFIGURE OUTPUT "${output}" CONTENT "#include \"vu_upper_operands.h\"\n${upper}" @ONLY)
endfunction()
