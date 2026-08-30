/* decompiled from Engine for patterns: ['sub_1800B6150', 'sub_1800B63E0', 'sub_1800B6D00', 'sub_1800B7050', 'sub_1800B75F0', 'sub_1800B79C0', 'GraphicsShader2::Initialize', 'GraphicsShader2::FindStyleByName', 'GraphicsShader2::Begin'] */


/* ==== 1800B6150  sub_1800B6150 ==== */
__int64 __fastcall sub_1800B6150(__int64 a1, _QWORD *a2, _DWORD *a3, _DWORD *a4, _DWORD *a5)
{
  unsigned int *v5; // rax
  unsigned __int64 v10; // r12
  __int64 v11; // rbx
  int v12; // r10d
  int *v13; // rax
  int v14; // r8d
  _DWORD *v15; // rax
  void *v16; // r15
  unsigned int v17; // esi
  int v18; // r8d
  _DWORD *v19; // rdx
  int *v20; // rax
  int v21; // ecx
  unsigned int v22; // eax
  size_t v23; // rax
  unsigned __int64 v24; // kr00_8
  _OWORD *v25; // rbx
  __int64 v26; // rax
  __int64 v27; // rcx
  __int64 v28; // rax
  __int64 result; // rax

  v5 = (unsigned int *)a2[1];
  v10 = *v5++;
  a2[1] = v5;
  v11 = (unsigned int)v10;
  v12 = *v5;
  a2[1] = v5 + 1;
  *a3 = v12;
  v13 = (int *)a2[1];
  v14 = *v13;
  a2[1] = v13 + 1;
  *(_DWORD *)(a1 + 140) = v14;
  v15 = operator new(saturated_mul(v10, 0xCuLL));
  v16 = v15;
  *a4 = -1;
  *a5 = -1;
  v17 = 0;
  v18 = 0;
  if ( (_DWORD)v10 )
  {
    v19 = v15 + 2;
    do
    {
      *(v19 - 2) = 0;
      v20 = (int *)a2[1];
      v21 = *v20;
      a2[1] = v20 + 1;
      *(v19 - 1) = v21;
      switch ( v21 )
      {
        case 0:
        case 1:
        case 2:
        case 3:
          *v19 = 2;
          v18 += 12;
          break;
        case 4:
        case 7:
        case 8:
        case 9:
        case 10:
        case 11:
        case 12:
        case 13:
          *v19 = 1;
          v18 += 8;
          break;
        case 5:
          *v19 = 3;
          *a5 = v18;
          v18 += 16;
          break;
        case 6:
          *a4 = v18;
          *v19 = 4;
          goto LABEL_9;
        case 14:
          *v19 = 4;
          *(_BYTE *)(a1 + 616) = 1;
LABEL_9:
          v18 += 4;
          break;
        default:
          break;
      }
      v19 += 3;
      --v11;
    }
    while ( v11 );
  }
  *(_QWORD *)(a1 + 160) = (*(__int64 (__fastcall **)(_QWORD, void *, _QWORD))(**(_QWORD **)(*(_QWORD *)(a1 + 128) + 88LL)
                                                                            + 336LL))(
                            *(_QWORD *)(*(_QWORD *)(a1 + 128) + 88LL),
                            v16,
                            (unsigned int)v10);
  if ( v16 )
    j_j_free_0(v16);
  v22 = *(_DWORD *)(a1 + 140);
  if ( !v22 )
    return 0LL;
  if ( !*(_DWORD *)(a1 + 144) )
  {
    v24 = v22;
    v23 = 32LL * v22;
    if ( !is_mul_ok(v24, 0x20uLL) )
      v23 = -1LL;
    *(_QWORD *)(a1 + 584) = operator new(v23);
  }
  v25 = (_OWORD *)(*a2 + (unsigned int)(*((_DWORD *)a2 + 2) - *(_DWORD *)a2));
  v26 = (*(__int64 (__fastcall **)(_QWORD, _QWORD, _OWORD *, _QWORD))(**(_QWORD **)(*(_QWORD *)(a1 + 128) + 88LL) + 288LL))(
          *(_QWORD *)(*(_QWORD *)(a1 + 128) + 88LL),
          (unsigned int)(*a3 * *(_DWORD *)(a1 + 140)),
          v25,
          0LL);
  *(_QWORD *)(a1 + 152) = v26;
  if ( v26 )
  {
    if ( *(_QWORD *)(a1 + 584) && *(_DWORD *)(a1 + 140) )
    {
      v27 = 0LL;
      do
      {
        v28 = *(_QWORD *)(a1 + 584);
        v27 += 32LL;
        ++v17;
        *(_OWORD *)(v28 + v27 - 32) = *v25;
        *(_OWORD *)(v28 + v27 - 16) = v25[1];
        v25 = (_OWORD *)((char *)v25 + (unsigned int)*a3);
      }
      while ( v17 < *(_DWORD *)(a1 + 140) );
    }
    a2[1] += *a3 * *(_DWORD *)(a1 + 140);
    return 0LL;
  }
  result = 2LL;
  a2[1] += *a3 * *(_DWORD *)(a1 + 140);
  return result;
}


/* ==== 1800B63E0  sub_1800B63E0 ==== */
__int64 __fastcall sub_1800B63E0(__int64 a1, __int64 a2)
{
  int *v4; // rax
  int v5; // r8d
  unsigned int *v6; // rax
  unsigned __int64 v7; // r8
  __int64 v8; // rbp
  __int64 v9; // rax
  bool v10; // cf
  size_t v11; // rax
  _QWORD *v12; // rax
  _QWORD *v13; // rbx
  unsigned int v14; // eax
  size_t v15; // rax
  unsigned __int64 v16; // kr00_8
  int v17; // ebx
  __int64 v18; // rax
  void *v19; // rcx
  unsigned int v20; // r15d
  __int64 v21; // r14
  int *v22; // rax
  int v23; // ecx
  int *v24; // rax
  int v25; // ecx
  int *v26; // rax
  int v27; // ecx
  int *v28; // rax
  int v29; // ecx
  __int64 v30; // rcx
  int *v31; // rax
  int v32; // xmm0_4
  int *v33; // rax
  int v34; // xmm1_4
  int *v35; // rax
  int v36; // xmm0_4
  __int64 v37; // rcx
  int *v38; // rax
  int v39; // xmm0_4
  int *v40; // rax
  int v41; // xmm1_4
  int *v42; // rax
  int v43; // xmm0_4
  unsigned int *v44; // rax
  unsigned int v45; // ebx
  __int64 v46; // rbp
  __int64 v47; // r8
  int *v48; // rax
  int v49; // edx

  v4 = *(int **)(a2 + 8);
  v5 = *v4;
  *(_QWORD *)(a2 + 8) = v4 + 1;
  *(_DWORD *)(a1 + 136) = v5;
  v6 = *(unsigned int **)(a2 + 8);
  v7 = *v6;
  *(_QWORD *)(a2 + 8) = v6 + 1;
  *(_DWORD *)(a1 + 184) = v7;
  v8 = (unsigned int)v7;
  v9 = 72 * v7;
  if ( !is_mul_ok(v7, 0x48uLL) )
    v9 = -1LL;
  v10 = __CFADD__(v9, 8LL);
  v11 = v9 + 8;
  if ( v10 )
    v11 = -1LL;
  v12 = operator new(v11);
  if ( v12 )
  {
    *v12 = v8;
    v13 = v12 + 1;
    `eh vector constructor iterator'(v12 + 1, 0x48uLL, (unsigned int)v8, sub_1800B6710, sub_1800B6730);
  }
  else
  {
    v13 = 0LL;
  }
  *(_QWORD *)(a1 + 176) = v13;
  v14 = *(_DWORD *)(a1 + 136);
  if ( v14 )
  {
    if ( !*(_DWORD *)(a1 + 144) )
    {
      v16 = v14;
      v15 = 6LL * v14;
      if ( !is_mul_ok(v16, 6uLL) )
        v15 = -1LL;
      *(_QWORD *)(a1 + 592) = operator new(v15);
    }
    v17 = 6 * *(_DWORD *)(a1 + 136);
    v18 = (*(__int64 (__fastcall **)(_QWORD, _QWORD, __int64, _QWORD, _DWORD))(**(_QWORD **)(*(_QWORD *)(a1 + 128) + 88LL)
                                                                             + 352LL))(
            *(_QWORD *)(*(_QWORD *)(a1 + 128) + 88LL),
            (unsigned int)(3 * *(_DWORD *)(a1 + 136)),
            2LL,
            *(_QWORD *)a2 + (unsigned int)(*(_DWORD *)(a2 + 8) - *(_DWORD *)a2),
            0);
    *(_QWORD *)(a1 + 168) = v18;
    if ( v18 && (v19 = *(void **)(a1 + 592)) != 0LL )
    {
      memcpy(v19, *(const void **)(a2 + 8), v17);
      *(_QWORD *)(a2 + 8) += v17;
    }
    else
    {
      *(_QWORD *)(a2 + 8) += v17;
    }
  }
  else
  {
    *(_QWORD *)(a1 + 168) = 0LL;
  }
  v20 = 0;
  if ( *(_DWORD *)(a1 + 184) )
  {
    v21 = 0LL;
    do
    {
      v22 = *(int **)(a2 + 8);
      v23 = *v22;
      *(_QWORD *)(a2 + 8) = v22 + 1;
      *(_DWORD *)(v21 + *(_QWORD *)(a1 + 176)) = v23;
      v24 = *(int **)(a2 + 8);
      v25 = *v24;
      *(_QWORD *)(a2 + 8) = v24 + 1;
      *(_DWORD *)(*(_QWORD *)(a1 + 176) + v21 + 4) = v25;
      v26 = *(int **)(a2 + 8);
      v27 = *v26;
      *(_QWORD *)(a2 + 8) = v26 + 1;
      *(_DWORD *)(*(_QWORD *)(a1 + 176) + v21 + 8) = v27;
      v28 = *(int **)(a2 + 8);
      v29 = *v28;
      *(_QWORD *)(a2 + 8) = v28 + 1;
      *(_DWORD *)(*(_QWORD *)(a1 + 176) + v21 + 64) = v29;
      v30 = *(_QWORD *)(a1 + 176);
      v31 = *(int **)(a2 + 8);
      v32 = *v31;
      *(_QWORD *)(a2 + 8) = v31 + 1;
      *(_DWORD *)(v30 + v21 + 40) = v32;
      v33 = *(int **)(a2 + 8);
      v34 = *v33;
      *(_QWORD *)(a2 + 8) = v33 + 1;
      *(_DWORD *)(v30 + v21 + 44) = v34;
      v35 = *(int **)(a2 + 8);
      v36 = *v35;
      *(_QWORD *)(a2 + 8) = v35 + 1;
      *(_DWORD *)(v30 + v21 + 48) = v36;
      v37 = *(_QWORD *)(a1 + 176);
      v38 = *(int **)(a2 + 8);
      v39 = *v38;
      *(_QWORD *)(a2 + 8) = v38 + 1;
      *(_DWORD *)(v37 + v21 + 52) = v39;
      v40 = *(int **)(a2 + 8);
      v41 = *v40;
      *(_QWORD *)(a2 + 8) = v40 + 1;
      *(_DWORD *)(v37 + v21 + 56) = v41;
      v42 = *(int **)(a2 + 8);
      v43 = *v42;
      *(_QWORD *)(a2 + 8) = v42 + 1;
      *(_DWORD *)(v37 + v21 + 60) = v43;
      v44 = *(unsigned int **)(a2 + 8);
      v45 = *v44;
      *(_QWORD *)(a2 + 8) = v44 + 1;
      v46 = v45;
      sub_180031940(*(_QWORD *)(a1 + 176) + 8 * (9LL * (int)v20 + 2), v45);
      if ( v45 )
      {
        v47 = 0LL;
        do
        {
          v48 = *(int **)(a2 + 8);
          v49 = *v48;
          *(_QWORD *)(a2 + 8) = v48 + 1;
          *(_DWORD *)(v47 + *(_QWORD *)(*(_QWORD *)(a1 + 176) + v21 + 16)) = v49;
          v47 += 4LL;
          --v46;
        }
        while ( v46 );
      }
      ++v20;
      v21 += 72LL;
    }
    while ( v20 < *(_DWORD *)(a1 + 184) );
  }
  if ( *(_QWORD *)(a1 + 168) || !*(_DWORD *)(a1 + 136) )
    return 0LL;
  else
    return 2LL;
}


/* ==== 1800B6D00  sub_1800B6D00 ==== */
char __fastcall sub_1800B6D00(__int64 a1, __int64 a2)
{
  __int64 v3; // rbx
  unsigned int *v4; // rax
  unsigned int v5; // edi
  _QWORD *v6; // r12
  __int64 v7; // r13
  unsigned __int64 v8; // rcx
  unsigned __int64 v9; // r8
  unsigned int *v10; // rax
  unsigned int v11; // r9d
  void *v12; // rdx
  __int64 v13; // rbx
  unsigned int v14; // r14d
  __int64 v15; // rdi
  _QWORD *v16; // rax
  bool v17; // zf
  _QWORD *v18; // rax
  _QWORD *v19; // rbx
  __int64 v20; // r15
  unsigned int *v21; // rax
  unsigned int v22; // r14d
  unsigned int i; // edi
  unsigned int *v24; // rax
  unsigned int v25; // ecx
  void *v26; // rdx
  __int64 v27; // rbx
  _QWORD *v28; // rdx
  void *v29; // rcx
  unsigned __int64 v30; // rax
  void *v31; // rcx
  unsigned __int64 v32; // rax
  _QWORD v34[2]; // [rsp+30h] [rbp-D0h] BYREF
  unsigned __int64 v35; // [rsp+40h] [rbp-C0h]
  unsigned __int64 v36; // [rsp+48h] [rbp-B8h]
  _QWORD v37[3]; // [rsp+50h] [rbp-B0h] BYREF
  unsigned __int64 v38; // [rsp+68h] [rbp-98h]
  __int64 v39; // [rsp+70h] [rbp-90h]
  int v40; // [rsp+78h] [rbp-88h] BYREF
  __int128 v41; // [rsp+80h] [rbp-80h]
  __int128 v42; // [rsp+90h] [rbp-70h]
  __int128 v43; // [rsp+A0h] [rbp-60h]
  __int128 v44; // [rsp+B0h] [rbp-50h]
  __int64 v45; // [rsp+C0h] [rbp-40h]
  _OWORD v46[4]; // [rsp+D0h] [rbp-30h] BYREF
  __int64 v47; // [rsp+110h] [rbp+10h]
  int v49; // [rsp+168h] [rbp+68h] BYREF
  unsigned int v50; // [rsp+170h] [rbp+70h]

  v39 = -2LL;
  v3 = a1;
  v4 = *(unsigned int **)(a2 + 8);
  v50 = *v4;
  v5 = v50;
  *(_QWORD *)(a2 + 8) = v4 + 1;
  v6 = (_QWORD *)(a1 + 288);
  sub_1800BCE00(a1 + 288, v5);
  v7 = 0LL;
  if ( v5 )
  {
    do
    {
      v8 = 15LL;
      v36 = 15LL;
      v9 = 0LL;
      v35 = 0LL;
      LOBYTE(v34[0]) = 0;
      v10 = *(unsigned int **)(a2 + 8);
      v11 = *v10;
      v12 = v10 + 1;
      *(_QWORD *)(a2 + 8) = v10 + 1;
      if ( v11 <= 0x100000 && v11 + (_DWORD)v12 - *(_DWORD *)a2 <= *(_DWORD *)(a2 + 16) )
      {
        v13 = v11;
        sub_180023F80(v34, v12, v11);
        *(_QWORD *)(a2 + 8) += v13;
        v8 = v36;
        v9 = v35;
        v3 = a1;
      }
      v14 = 0;
      if ( v9 )
      {
        v15 = 0LL;
        while ( 1 )
        {
          v16 = v34;
          if ( v8 >= 0x10 )
            v16 = (_QWORD *)v34[0];
          v17 = *((_BYTE *)v16 + v15) == 92;
          v18 = v34;
          if ( v17 )
          {
            if ( v8 >= 0x10 )
              v18 = (_QWORD *)v34[0];
            *((_BYTE *)v18 + v15) = 47;
          }
          else
          {
            if ( v8 >= 0x10 )
              v18 = (_QWORD *)v34[0];
            v19 = v34;
            if ( v8 >= 0x10 )
              v19 = (_QWORD *)v34[0];
            *((_BYTE *)v19 + v15) = tolower(*((char *)v18 + v15));
          }
          v15 = ++v14;
          if ( v14 >= v35 )
            break;
          v8 = v36;
        }
        v3 = a1;
      }
      sub_1800B6770(v3, (unsigned int)v7, v34);
      v20 = 40 * v7;
      sub_1800B8730(v3, 40 * v7 + *v6, v34);
      v21 = *(unsigned int **)(a2 + 8);
      v22 = *v21;
      *(_QWORD *)(a2 + 8) = v21 + 1;
      for ( i = 0; i < v22; ++i )
      {
        v38 = 15LL;
        v37[2] = 0LL;
        LOBYTE(v37[0]) = 0;
        v24 = *(unsigned int **)(a2 + 8);
        v25 = *v24;
        v26 = v24 + 1;
        *(_QWORD *)(a2 + 8) = v24 + 1;
        if ( v25 > 0x100000
          || v25 + (_DWORD)v26 - *(_DWORD *)a2 > *(_DWORD *)(a2 + 16)
          || (v27 = v25,
              sub_180023F80(v37, v26, v25),
              *(_QWORD *)(a2 + 8) += v27,
              v3 = a1,
              v28 = (_QWORD *)v37[0],
              v38 < 0x10) )
        {
          v28 = v37;
        }
        GAME::Name::Create(&v49, v28);
        if ( (unsigned __int8)sub_1800B8220(v3, a2, v46, &v49, v20 + *v6) )
        {
          v40 = v49;
          v41 = v46[0];
          v42 = v46[1];
          v43 = v46[2];
          v44 = v46[3];
          v45 = v47;
          sub_1800BD920(v20 + *v6 + 16LL, &v40);
        }
        if ( v38 >= 0x10 )
        {
          v29 = (void *)v37[0];
          if ( v38 + 1 >= 0x1000 )
          {
            if ( (v37[0] & 0x1F) != 0 )
              invalid_parameter_noinfo_noreturn();
            v30 = *(_QWORD *)(v37[0] - 8LL);
            if ( v30 >= v37[0] )
              invalid_parameter_noinfo_noreturn();
            if ( v37[0] - v30 < 8 )
              invalid_parameter_noinfo_noreturn();
            if ( v37[0] - v30 > 0x27 )
              invalid_parameter_noinfo_noreturn();
            v29 = *(void **)(v37[0] - 8LL);
          }
          j_free_0(v29);
        }
      }
      if ( v36 >= 0x10 )
      {
        v31 = (void *)v34[0];
        if ( v36 + 1 >= 0x1000 )
        {
          if ( (v34[0] & 0x1F) != 0 )
            invalid_parameter_noinfo_noreturn();
          v32 = *(_QWORD *)(v34[0] - 8LL);
          if ( v32 >= v34[0] )
            invalid_parameter_noinfo_noreturn();
          if ( v34[0] - v32 < 8 )
            invalid_parameter_noinfo_noreturn();
          if ( v34[0] - v32 > 0x27 )
            invalid_parameter_noinfo_noreturn();
          v31 = *(void **)(v34[0] - 8LL);
        }
        j_free_0(v31);
      }
      v7 = (unsigned int)(v7 + 1);
    }
    while ( (unsigned int)v7 < v50 );
  }
  return 1;
}


/* ==== 1800B7050  sub_1800B7050 ==== */
char __fastcall sub_1800B7050(__int64 a1, __int64 a2)
{
  unsigned int *v4; // rax
  unsigned __int64 v5; // r8
  __int64 v6; // rsi
  __int64 v7; // rax
  bool v8; // cf
  size_t v9; // rax
  _QWORD *v10; // rax
  __int64 v11; // rdx
  __int64 i; // r8
  __int64 v13; // r9
  _QWORD *v14; // rbp
  unsigned int v15; // ebp
  _OWORD *v16; // rax
  __int64 v17; // rsi
  size_t v18; // r8
  int *v19; // rax
  int v20; // ecx
  int *v21; // rax
  int v22; // ecx
  int *v23; // rax
  int v24; // xmm0_4
  int *v25; // rax
  int v26; // xmm1_4
  int *v27; // rax
  int v28; // xmm0_4
  int *v29; // rax
  int v30; // xmm1_4
  int *v31; // rax
  int v32; // xmm0_4
  int *v33; // rax
  int v34; // xmm1_4
  int *v35; // rax
  int v36; // xmm0_4
  int *v37; // rax
  int v38; // xmm1_4
  int *v39; // rax
  int v40; // xmm0_4
  int *v41; // rax
  int v42; // xmm1_4
  int *v43; // rax
  int v44; // xmm0_4
  int *v45; // rax
  int v46; // xmm1_4
  unsigned int v47; // edi
  __int64 v48; // rsi
  int v49; // r10d
  int v50; // eax
  int v51; // r10d
  __int64 v52; // r11
  __int64 v53; // r8
  unsigned int v54; // ebp
  __int64 v55; // r14
  _QWORD *ThreadLocalStoragePointer; // r15
  __int64 v57; // rdi
  __int64 v58; // rsi
  _OWORD *v59; // rax
  int j; // r11d
  int v61; // r11d
  _OWORD Src[4]; // [rsp+48h] [rbp-70h] BYREF
  unsigned __int64 v64; // [rsp+C0h] [rbp+8h] BYREF
  _QWORD *v65; // [rsp+C8h] [rbp+10h] BYREF

  v4 = *(unsigned int **)(a2 + 8);
  v5 = *v4;
  *(_QWORD *)(a2 + 8) = v4 + 1;
  *(_DWORD *)(a1 + 144) = v5;
  v6 = (unsigned int)v5;
  v64 = v5;
  v7 = 152 * v5;
  if ( !is_mul_ok(v5, 0x98uLL) )
    v7 = -1LL;
  v8 = __CFADD__(v7, 8LL);
  v9 = v7 + 8;
  if ( v8 )
    v9 = -1LL;
  v10 = operator new(v9);
  v65 = v10;
  if ( v10 )
  {
    *v10 = v6;
    v14 = v10 + 1;
    `eh vector constructor iterator'(
      v10 + 1,
      0x98uLL,
      (unsigned int)v6,
      sub_1800B75D0,
      (void (*)(void *))GAME::SoundDescriptor::~SoundDescriptor);
  }
  else
  {
    v14 = 0LL;
  }
  *(_QWORD *)(a1 + 232) = v14;
  v15 = 0;
  for ( LODWORD(v64) = 0; v15 < *(_DWORD *)(a1 + 144); LODWORD(v64) = v15 )
  {
    v16 = *(_OWORD **)(a2 + 8);
    Src[0] = *v16;
    Src[1] = v16[1];
    *(_QWORD *)(a2 + 8) = v16 + 2;
    v17 = 152LL * (int)v15;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232)) = *(_DWORD *)GAME::Name::Create(&v65, Src);
    if ( LOBYTE(Src[0]) )
    {
      v18 = -1LL;
      do
        ++v18;
      while ( *((_BYTE *)Src + v18) );
    }
    else
    {
      v18 = 0LL;
    }
    sub_180023F80((void *)(v17 + *(_QWORD *)(a1 + 232) + 8LL), Src, v18);
    sub_1800BCEF0(a1 + 240, v17 + *(_QWORD *)(a1 + 232), &v64);
    v19 = *(int **)(a2 + 8);
    v20 = *v19;
    *(_QWORD *)(a2 + 8) = v19 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 144) = v20;
    v21 = *(int **)(a2 + 8);
    v22 = *v21;
    *(_QWORD *)(a2 + 8) = v21 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 140) = v22;
    v23 = *(int **)(a2 + 8);
    v24 = *v23;
    *(_QWORD *)(a2 + 8) = v23 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 40) = v24;
    v25 = *(int **)(a2 + 8);
    v26 = *v25;
    *(_QWORD *)(a2 + 8) = v25 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 44) = v26;
    v27 = *(int **)(a2 + 8);
    v28 = *v27;
    *(_QWORD *)(a2 + 8) = v27 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 48) = v28;
    v29 = *(int **)(a2 + 8);
    v30 = *v29;
    *(_QWORD *)(a2 + 8) = v29 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 52) = v30;
    v31 = *(int **)(a2 + 8);
    v32 = *v31;
    *(_QWORD *)(a2 + 8) = v31 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 56) = v32;
    v33 = *(int **)(a2 + 8);
    v34 = *v33;
    *(_QWORD *)(a2 + 8) = v33 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 60) = v34;
    v35 = *(int **)(a2 + 8);
    v36 = *v35;
    *(_QWORD *)(a2 + 8) = v35 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 64) = v36;
    v37 = *(int **)(a2 + 8);
    v38 = *v37;
    *(_QWORD *)(a2 + 8) = v37 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 68) = v38;
    v39 = *(int **)(a2 + 8);
    v40 = *v39;
    *(_QWORD *)(a2 + 8) = v39 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 72) = v40;
    v41 = *(int **)(a2 + 8);
    v42 = *v41;
    *(_QWORD *)(a2 + 8) = v41 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 76) = v42;
    v43 = *(int **)(a2 + 8);
    v44 = *v43;
    *(_QWORD *)(a2 + 8) = v43 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 80) = v44;
    v45 = *(int **)(a2 + 8);
    v46 = *v45;
    *(_QWORD *)(a2 + 8) = v45 + 1;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 84) = v46;
    *(_DWORD *)(v17 + *(_QWORD *)(a1 + 232) + 136) = -1;
    ++v15;
  }
  v47 = 0;
  if ( *(_DWORD *)(a1 + 144) )
  {
    v13 = 0LL;
    do
    {
      for ( i = 0LL; (int)i < *(_DWORD *)(v13 + *(_QWORD *)(a1 + 232) + 140); i = (unsigned int)(i + 1) )
      {
        v11 = *(_QWORD *)(a1 + 232);
        *(_DWORD *)(152LL * ((int)i + *(_DWORD *)(v11 + v13 + 144)) + v11 + 136) = v47;
      }
      v48 = *(_QWORD *)(a1 + 232);
      v49 = 0;
      if ( *(int *)(v48 + v13 + 140) > 0 )
      {
        i = v48 + 152LL * *(int *)(v48 + v13 + 144);
        do
        {
          v50 = sub_1800BB0D0(a1, i) + 1;
          i = v53 + 152;
          if ( v50 <= v51 )
            v50 = v51;
          v49 = v50;
        }
        while ( v52 != 1 );
      }
      *(_DWORD *)(v48 + v13 + 148) = v49;
      ++v47;
      v13 += 152LL;
    }
    while ( v47 < *(_DWORD *)(a1 + 144) );
  }
  v54 = 0;
  if ( *(_DWORD *)(a1 + 144) )
  {
    v55 = (unsigned int)TlsIndex;
    ThreadLocalStoragePointer = NtCurrentTeb()->ThreadLocalStoragePointer;
    v57 = 0LL;
    do
    {
      if ( *(_DWORD *)(v57 + *(_QWORD *)(a1 + 232) + 136) == -1 )
      {
        if ( dword_18041BD10 > *(_DWORD *)(ThreadLocalStoragePointer[v55] + 4LL) )
        {
          Init_thread_header(&dword_18041BD10, v11, i, v13);
          if ( dword_18041BD10 == -1 )
          {
            xmmword_180415380 = xmmword_1803460E0;
            xmmword_180415390 = xmmword_1803460E0;
            LODWORD(xmmword_1804153A0) = 1065353216;
            *(_QWORD *)((char *)&xmmword_1804153A0 + 4) = _mm_unpacklo_ps((__m128)0LL, (__m128)0LL).m128_u64[0];
            HIDWORD(xmmword_1804153A0) = 0;
            Init_thread_footer(&dword_18041BD10);
          }
        }
        v58 = 152LL * (int)v54;
        v59 = (_OWORD *)sub_1800245D0(Src, &xmmword_180415380, v58 + *(_QWORD *)(a1 + 232) + 40LL);
        *(_OWORD *)(v13 + v57 + 88) = *v59;
        *(_OWORD *)(v13 + v57 + 104) = v59[1];
        *(_OWORD *)(v13 + v57 + 120) = v59[2];
        for ( j = 0; j < *(_DWORD *)(v57 + *(_QWORD *)(a1 + 232) + 140); j = v61 + 1 )
          sub_1800BA030(
            a1,
            (unsigned int)(j + *(_DWORD *)(*(_QWORD *)(a1 + 232) + v57 + 144)),
            v58 + *(_QWORD *)(a1 + 232) + 88LL);
      }
      ++v54;
      v57 += 152LL;
    }
    while ( v54 < *(_DWORD *)(a1 + 144) );
  }
  return 1;
}


/* ==== 1800B75F0  sub_1800B75F0 ==== */
char __fastcall sub_1800B75F0(GAME::Object *this, __int64 a2)
{
  unsigned int *v2; // rax
  unsigned __int64 v5; // r8
  __int64 v6; // rbx
  char *v7; // rax
  unsigned int v8; // ebp
  _DWORD *v9; // rcx
  bool v10; // zf
  __int64 v11; // rsi
  _OWORD *v12; // rax
  __int128 v13; // xmm1
  __int64 v14; // rcx
  _DWORD *v15; // rax
  int v16; // xmm0_4
  __int64 v17; // rcx
  __int64 v18; // rcx
  __m128 v19; // xmm5
  __m128 v20; // xmm6
  float v21; // xmm4_4
  float v22; // xmm0_4
  __int64 v23; // rcx
  __m128 v24; // xmm5
  __m128 v25; // xmm6
  float v26; // xmm4_4
  float v27; // xmm0_4
  __int64 v28; // rcx
  __m128 v29; // xmm5
  __m128 v30; // xmm6
  float v31; // xmm4_4
  float v32; // xmm3_4
  _DWORD *v33; // rax
  __int64 v34; // rbx
  GAME::Engine *v35; // rbx
  __int64 v36; // rdi
  const char *ObjectName; // rax
  _OWORD v39[2]; // [rsp+48h] [rbp-60h] BYREF
  char v40; // [rsp+68h] [rbp-40h]
  char *v41; // [rsp+B0h] [rbp+8h] BYREF

  v2 = *(unsigned int **)(a2 + 8);
  v5 = *v2;
  *(_QWORD *)(a2 + 8) = v2 + 1;
  v6 = (unsigned int)v5;
  *((_DWORD *)this + 54) = v5;
  v7 = (char *)operator new(saturated_mul(v5, 0x44uLL));
  v8 = 0;
  v41 = v7;
  if ( v7 )
  {
    if ( v6 )
    {
      v9 = v7 + 60;
      do
      {
        *v9 = 0;
        v9 += 17;
        --v6;
      }
      while ( v6 );
    }
  }
  else
  {
    v7 = 0LL;
  }
  v10 = *((_DWORD *)this + 54) == 0;
  *((_QWORD *)this + 28) = v7;
  if ( !v10 )
  {
    v11 = 0LL;
    do
    {
      v12 = *(_OWORD **)(a2 + 8);
      v40 = 0;
      v39[0] = *v12;
      v13 = v12[1];
      *(_QWORD *)(a2 + 8) = v12 + 2;
      v39[1] = v13;
      *(_DWORD *)(v11 + *((_QWORD *)this + 28) + 60) = *(_DWORD *)GAME::Name::Create(&v41, v39);
      v14 = *((_QWORD *)this + 28);
      v15 = *(_DWORD **)(a2 + 8);
      *(_DWORD *)(v11 + v14) = *v15;
      *(_DWORD *)(v11 + v14 + 4) = v15[1];
      v16 = v15[2];
      v15 += 3;
      *(_DWORD *)(v11 + v14 + 8) = v16;
      *(_QWORD *)(a2 + 8) = v15;
      v17 = *((_QWORD *)this + 28);
      *(_DWORD *)(v11 + v17 + 12) = *v15;
      *(_DWORD *)(v11 + v17 + 16) = v15[1];
      *(_DWORD *)(v11 + v17 + 20) = v15[2];
      *(_DWORD *)(v11 + v17 + 24) = v15[3];
      *(_DWORD *)(v11 + v17 + 28) = v15[4];
      *(_DWORD *)(v11 + v17 + 32) = v15[5];
      *(_DWORD *)(v11 + v17 + 36) = v15[6];
      *(_DWORD *)(v11 + v17 + 40) = v15[7];
      *(_DWORD *)(v11 + v17 + 44) = v15[8];
      *(_DWORD *)(v11 + v17 + 48) = v15[9];
      *(_DWORD *)(v11 + v17 + 52) = v15[10];
      *(_DWORD *)(v11 + v17 + 56) = v15[11];
      *(_QWORD *)(a2 + 8) = v15 + 12;
      v18 = *((_QWORD *)this + 28);
      v19 = (__m128)*(unsigned int *)(v11 + v18 + 12);
      v20 = (__m128)*(unsigned int *)(v11 + v18 + 16);
      v21 = *(float *)(v11 + v18 + 20);
      v22 = fsqrt(
              (float)((float)(v19.m128_f32[0] * v19.m128_f32[0]) + (float)(v20.m128_f32[0] * v20.m128_f32[0]))
            + (float)(v21 * v21));
      v19.m128_f32[0] = v19.m128_f32[0] * (float)(1.0 / v22);
      v20.m128_f32[0] = v20.m128_f32[0] * (float)(1.0 / v22);
      *(_QWORD *)(v11 + v18 + 12) = _mm_unpacklo_ps(v19, v20).m128_u64[0];
      *(float *)(v11 + v18 + 20) = v21 * (float)(1.0 / v22);
      v23 = *((_QWORD *)this + 28);
      v24 = (__m128)*(unsigned int *)(v11 + v23 + 24);
      v25 = (__m128)*(unsigned int *)(v11 + v23 + 28);
      v26 = *(float *)(v11 + v23 + 32);
      v27 = fsqrt(
              (float)((float)(v24.m128_f32[0] * v24.m128_f32[0]) + (float)(v25.m128_f32[0] * v25.m128_f32[0]))
            + (float)(v26 * v26));
      v24.m128_f32[0] = v24.m128_f32[0] * (float)(1.0 / v27);
      v25.m128_f32[0] = v25.m128_f32[0] * (float)(1.0 / v27);
      *(_QWORD *)(v11 + v23 + 24) = _mm_unpacklo_ps(v24, v25).m128_u64[0];
      *(float *)(v11 + v23 + 32) = v26 * (float)(1.0 / v27);
      v28 = *((_QWORD *)this + 28);
      v29 = (__m128)*(unsigned int *)(v11 + v28 + 36);
      v30 = (__m128)*(unsigned int *)(v11 + v28 + 40);
      v31 = *(float *)(v11 + v28 + 44);
      v32 = 1.0
          / fsqrt(
              (float)((float)(v29.m128_f32[0] * v29.m128_f32[0]) + (float)(v30.m128_f32[0] * v30.m128_f32[0]))
            + (float)(v31 * v31));
      v29.m128_f32[0] = v29.m128_f32[0] * v32;
      v30.m128_f32[0] = v30.m128_f32[0] * v32;
      *(_QWORD *)(v11 + v28 + 36) = _mm_unpacklo_ps(v29, v30).m128_u64[0];
      *(float *)(v11 + v28 + 44) = v31 * v32;
      v33 = *(_DWORD **)(a2 + 8);
      LODWORD(v28) = *v33;
      *(_QWORD *)(a2 + 8) = v33 + 1;
      *(_DWORD *)(v11 + *((_QWORD *)this + 28) + 64) = v28;
      v34 = *((_QWORD *)this + 28);
      if ( !finite(*(float *)(v11 + v34)) || !finite(*(float *)(v11 + v34 + 4)) || !finite(*(float *)(v11 + v34 + 8)) )
      {
        v35 = GAME::gEngine;
        v36 = *(_QWORD *)GAME::gEngine;
        ObjectName = GAME::Object::GetObjectName(this);
        (*(void (**)(GAME::Engine *, __int64, const char *, ...))(v36 + 24))(
          v35,
          2LL,
          "Mesh '%s' has a bad hit box",
          ObjectName);
        --v8;
        v11 -= 68LL;
        --*((_DWORD *)this + 54);
      }
      ++v8;
      v11 += 68LL;
    }
    while ( v8 < *((_DWORD *)this + 54) );
  }
  return 1;
}


/* ==== 1800B79C0  sub_1800B79C0 ==== */
char __fastcall sub_1800B79C0(__int64 a1, __int64 a2)
{
  unsigned int *v2; // rax
  _QWORD *v3; // rdi
  unsigned int v5; // ebx
  __int64 v6; // r14
  __int64 v7; // rbx
  unsigned int *v8; // rax
  unsigned int v9; // ebp
  unsigned int v10; // r9d
  _DWORD *v11; // rdx
  __int64 v12; // r8
  unsigned int v13; // eax
  __int64 v14; // r10
  __int64 v15; // rax
  int v16; // xmm0_4
  _DWORD *v17; // rdx
  __int64 v18; // rax
  int v19; // xmm0_4
  __int64 v20; // rax
  int v21; // xmm0_4
  __int64 v22; // rax
  int v23; // xmm0_4
  __int64 v24; // rax
  int v25; // xmm0_4
  __int64 v26; // rax
  int v27; // xmm0_4
  __int64 v28; // rax
  int v29; // xmm0_4
  __int64 v30; // rax
  int v31; // xmm0_4
  _DWORD *v32; // rdx
  __int64 v33; // r8
  __int64 v34; // r9
  __int64 v35; // rax
  int v36; // xmm0_4
  _DWORD *v37; // rdx
  __int64 v38; // rax
  int v39; // xmm0_4
  unsigned int v40; // esi
  __int64 v41; // rcx
  unsigned int v42; // ebp
  __int64 *v43; // rbx
  unsigned __int64 v44; // rcx
  __int64 v45; // r10
  __int64 v46; // r8
  __int64 v47; // rcx
  __int64 v48; // rax
  float v49; // xmm9_4
  float v50; // xmm8_4
  float v51; // xmm5_4
  __int64 v52; // rcx
  __m128 v53; // xmm4
  float v54; // xmm0_4
  __m128 v55; // xmm7
  float v56; // xmm9_4
  float v57; // xmm8_4
  float v58; // xmm5_4
  float v59; // xmm2_4
  float v60; // xmm6_4
  float v61; // xmm3_4
  _QWORD *v63; // [rsp+A0h] [rbp+8h]

  v2 = *(unsigned int **)(a2 + 8);
  v3 = (_QWORD *)(a1 + 344);
  v5 = *v2;
  *(_QWORD *)(a2 + 8) = v2 + 1;
  v6 = v5;
  sub_18003C770(a1 + 344, v5);
  if ( v5 )
  {
    v7 = 0LL;
    do
    {
      v63 = operator new(0x18uLL);
      *v63 = 0LL;
      v63[1] = 0LL;
      v63[2] = 0LL;
      *(_QWORD *)(v7 + *v3) = v63;
      v8 = *(unsigned int **)(a2 + 8);
      v9 = *v8;
      *(_QWORD *)(a2 + 8) = v8 + 1;
      sub_1800BD840(*(_QWORD *)(*v3 + v7), v9);
      v10 = 0;
      if ( v9 >= 4 )
      {
        v11 = *(_DWORD **)(a2 + 8);
        v12 = 0LL;
        v13 = ((v9 - 4) >> 2) + 1;
        v14 = v13;
        v10 = 4 * v13;
        do
        {
          v15 = **(_QWORD **)(v7 + *v3);
          *(_DWORD *)(v12 + v15) = *v11;
          *(_DWORD *)(v12 + v15 + 4) = v11[1];
          v16 = v11[2];
          v17 = v11 + 3;
          *(_DWORD *)(v12 + v15 + 8) = v16;
          *(_QWORD *)(a2 + 8) = v17;
          v18 = **(_QWORD **)(v7 + *v3);
          *(_DWORD *)(v18 + v12 + 12) = *v17;
          *(_DWORD *)(v18 + v12 + 16) = v17[1];
          v19 = v17[2];
          v17 += 3;
          *(_DWORD *)(v18 + v12 + 20) = v19;
          *(_QWORD *)(a2 + 8) = v17;
          v20 = **(_QWORD **)(v7 + *v3);
          *(_DWORD *)(v20 + v12 + 36) = *v17;
          *(_DWORD *)(v20 + v12 + 40) = v17[1];
          v21 = v17[2];
          v17 += 3;
          *(_DWORD *)(v20 + v12 + 44) = v21;
          *(_QWORD *)(a2 + 8) = v17;
          v22 = **(_QWORD **)(v7 + *v3);
          *(_DWORD *)(v22 + v12 + 48) = *v17;
          *(_DWORD *)(v22 + v12 + 52) = v17[1];
          v23 = v17[2];
          v17 += 3;
          *(_DWORD *)(v22 + v12 + 56) = v23;
          *(_QWORD *)(a2 + 8) = v17;
          v24 = **(_QWORD **)(v7 + *v3);
          *(_DWORD *)(v24 + v12 + 72) = *v17;
          *(_DWORD *)(v24 + v12 + 76) = v17[1];
          v25 = v17[2];
          v17 += 3;
          *(_DWORD *)(v24 + v12 + 80) = v25;
          *(_QWORD *)(a2 + 8) = v17;
          v26 = **(_QWORD **)(v7 + *v3);
          *(_DWORD *)(v26 + v12 + 84) = *v17;
          *(_DWORD *)(v26 + v12 + 88) = v17[1];
          v27 = v17[2];
          v17 += 3;
          *(_DWORD *)(v26 + v12 + 92) = v27;
          *(_QWORD *)(a2 + 8) = v17;
          v28 = **(_QWORD **)(v7 + *v3);
          *(_DWORD *)(v12 + v28 + 108) = *v17;
          *(_DWORD *)(v12 + v28 + 112) = v17[1];
          v29 = v17[2];
          v17 += 3;
          *(_QWORD *)(a2 + 8) = v17;
          *(_DWORD *)(v12 + v28 + 116) = v29;
          v30 = **(_QWORD **)(v7 + *v3);
          *(_DWORD *)(v30 + v12 + 120) = *v17;
          v12 += 144LL;
          *(_DWORD *)(v30 + v12 - 20) = v17[1];
          v31 = v17[2];
          v11 = v17 + 3;
          *(_DWORD *)(v30 + v12 - 16) = v31;
          *(_QWORD *)(a2 + 8) = v11;
          --v14;
        }
        while ( v14 );
      }
      if ( v10 < v9 )
      {
        v32 = *(_DWORD **)(a2 + 8);
        v33 = 36LL * v10;
        v34 = v9 - v10;
        do
        {
          v33 += 36LL;
          v35 = **(_QWORD **)(v7 + *v3);
          *(_DWORD *)(v33 + v35 - 36) = *v32;
          *(_DWORD *)(v33 + v35 - 32) = v32[1];
          v36 = v32[2];
          v37 = v32 + 3;
          *(_DWORD *)(v33 + v35 - 28) = v36;
          *(_QWORD *)(a2 + 8) = v37;
          v38 = **(_QWORD **)(v7 + *v3);
          *(_DWORD *)(v38 + v33 - 24) = *v37;
          *(_DWORD *)(v38 + v33 - 20) = v37[1];
          v39 = v37[2];
          v32 = v37 + 3;
          *(_DWORD *)(v38 + v33 - 16) = v39;
          *(_QWORD *)(a2 + 8) = v32;
          --v34;
        }
        while ( v34 );
      }
      v7 += 8LL;
      --v6;
    }
    while ( v6 );
  }
  v40 = 0;
  if ( (__int64)(v3[1] - *v3) >> 3 )
  {
    v41 = 0LL;
    do
    {
      v42 = 0;
      v43 = *(__int64 **)(*v3 + 8 * v41);
      v44 = (v43[1] - *v43) / 36;
      if ( v44 )
      {
        do
        {
          v45 = *v43;
          v46 = 9LL * (int)((v44 + v42 - 1) % v44);
          v47 = 9LL * (int)((v42 + 1) % v44);
          v48 = v42++;
          v49 = *(float *)(*v43 + 4 * v47) - *(float *)(*v43 + 4 * v46);
          v50 = *(float *)(*v43 + 4 * v47 + 4) - *(float *)(*v43 + 4 * v46 + 4);
          v51 = *(float *)(*v43 + 4 * v47 + 8) - *(float *)(*v43 + 4 * v46 + 8);
          v52 = 9 * v48;
          v53 = (__m128)*(unsigned int *)(*v43 + 36 * v48 + 12);
          v54 = fsqrt((float)((float)(v50 * v50) + (float)(v49 * v49)) + (float)(v51 * v51));
          v55 = (__m128)*(unsigned int *)(*v43 + 36 * v48 + 20);
          v56 = v49 * (float)(1.0 / v54);
          v57 = v50 * (float)(1.0 / v54);
          v58 = v51 * (float)(1.0 / v54);
          v59 = v55.m128_f32[0] * v56;
          v55.m128_f32[0] = (float)(v55.m128_f32[0] * v57) - (float)(*(float *)(*v43 + 36 * v48 + 16) * v58);
          v53.m128_f32[0] = (float)(v53.m128_f32[0] * v58) - v59;
          v60 = (float)(*(float *)(*v43 + 36 * v48 + 16) * v56) - (float)(*(float *)(*v43 + 36 * v48 + 12) * v57);
          v61 = 1.0
              / fsqrt(
                  (float)((float)(v53.m128_f32[0] * v53.m128_f32[0]) + (float)(v55.m128_f32[0] * v55.m128_f32[0]))
                + (float)(v60 * v60));
          v55.m128_f32[0] = v55.m128_f32[0] * v61;
          v53.m128_f32[0] = v53.m128_f32[0] * v61;
          *(_QWORD *)(v45 + 4 * v52 + 24) = _mm_unpacklo_ps(v55, v53).m128_u64[0];
          *(float *)(v45 + 4 * v52 + 32) = v60 * v61;
          v44 = (v43[1] - *v43) / 36;
        }
        while ( v42 < v44 );
      }
      v41 = ++v40;
    }
    while ( v40 < (unsigned __int64)((__int64)(v3[1] - *v3) >> 3) );
  }
  return 1;
}


/* ==== 1800E6670  GAME::GraphicsShader2::Initialize(std::basic_string<char,std::char_traits<char>,std::allocator<char>> const &,void const *,int) ==== */
__int64 __fastcall GAME::GraphicsShader2::Initialize(__int64 a1, void *a2, unsigned int *a3, unsigned int a4)
{
  void *v7; // rcx
  size_t v8; // rbx
  unsigned int v9; // r14d
  char *v10; // rdx
  unsigned int *v11; // rsi
  signed int v12; // edi
  char v13; // bl
  unsigned int v14; // ecx
  unsigned int *v15; // rsi
  __int64 v16; // rdi
  void **v17; // rdx
  void **v18; // rcx
  size_t v19; // rdi
  size_t v20; // r8
  size_t v21; // rax
  unsigned int v22; // eax
  unsigned int v23; // r12d
  char v24; // di
  unsigned int v25; // eax
  __int64 v26; // rcx
  unsigned int *v27; // rsi
  char v28; // cl
  void *Block; // [rsp+28h] [rbp-58h] BYREF
  unsigned int *v31; // [rsp+30h] [rbp-50h]
  unsigned int v32; // [rsp+38h] [rbp-48h]
  char v33; // [rsp+3Ch] [rbp-44h]
  void *Buf1[2]; // [rsp+40h] [rbp-40h] BYREF
  size_t Size; // [rsp+50h] [rbp-30h]
  unsigned __int64 v36; // [rsp+58h] [rbp-28h]
  void *Buf2[2]; // [rsp+60h] [rbp-20h] BYREF
  size_t v38; // [rsp+70h] [rbp-10h]
  unsigned __int64 v39; // [rsp+78h] [rbp-8h]
  unsigned int v40; // [rsp+C8h] [rbp+48h]
  signed int v41; // [rsp+C8h] [rbp+48h]

  v7 = (void *)(a1 + 128);
  v8 = -1LL;
  if ( v7 != a2 )
    sub_180024420(v7);
  v9 = 0;
  *(_DWORD *)(a1 + 176) = 0;
  *(_DWORD *)(a1 + 392) = 0;
  *(_DWORD *)(a1 + 184) = 0;
  *(_BYTE *)(a1 + 180) = 1;
  v10 = &aUnknown_1[24 * *(int *)(*(_QWORD *)(a1 + 160) + 136LL)];
  v39 = 15LL;
  v38 = 0LL;
  LOBYTE(Buf2[0]) = 0;
  if ( *v10 )
  {
    do
      ++v8;
    while ( v10[v8] );
  }
  else
  {
    v8 = 0LL;
  }
  sub_180023F80(Buf2, v10, v8);
  Block = a3;
  v32 = a4;
  v33 = 0;
  v40 = *a3;
  v11 = a3 + 1;
  v31 = a3 + 1;
  if ( (_BYTE)v40 != 83 && BYTE1(v40) != 83 && BYTE2(v40) != 72 || HIBYTE(v40) != 4 )
  {
    v9 = 4;
    goto LABEL_52;
  }
  v12 = 0;
  v41 = 0;
  v13 = 0;
  while ( (int)v31 - (int)a3 < a4 )
  {
    v36 = 15LL;
    Size = 0LL;
    LOBYTE(Buf1[0]) = 0;
    v14 = *v11;
    v15 = v11 + 1;
    v31 = v15;
    if ( v14 > 0x100000 || (unsigned int)v15 + v14 - (_DWORD)a3 > a4 )
      goto LABEL_51;
    v16 = v14;
    sub_180023F80(Buf1, v15, v14);
    v11 = (unsigned int *)((char *)v15 + v16);
    v31 = v11;
    v17 = Buf2;
    if ( v39 >= 0x10 )
      v17 = (void **)Buf2[0];
    v18 = Buf1;
    if ( v36 >= 0x10 )
      v18 = (void **)Buf1[0];
    v19 = v38;
    v20 = v38;
    v21 = Size;
    if ( Size < v38 )
      v20 = Size;
    if ( !v20 )
      goto LABEL_24;
    if ( !memcmp(v18, v17, v20) )
    {
      v21 = Size;
LABEL_24:
      if ( v21 >= v19 )
        v13 = v21 <= v19;
    }
    if ( (int)v31 - (int)a3 >= a4 )
    {
      v12 = v41;
    }
    else
    {
      v12 = *v11;
      v41 = *v11++;
      v31 = v11;
    }
    if ( !v13 )
    {
      v11 = (unsigned int *)((char *)v11 + v12);
      v31 = v11;
    }
    if ( v36 >= 0x10 )
      sub_180024330(Buf1[0], v36 + 1, 1LL);
    if ( v13 )
      break;
  }
  v22 = (_DWORD)v31 - (_DWORD)a3;
  v23 = (_DWORD)v31 - (_DWORD)a3 + v12;
  v24 = 1;
  if ( v22 < a4 )
  {
    do
    {
      if ( !v24 )
        break;
      if ( !v13 )
        goto LABEL_50;
      v25 = *v11;
      v26 = (int)v11[1];
      v27 = v11 + 2;
      v31 = v27;
      if ( v25 == 1 )
      {
        v13 = sub_1800E8590(a1, &Block);
        v11 = v31;
      }
      else if ( v25 )
      {
        if ( v25 == 2 )
        {
          v13 = sub_1800E8C30(a1, &Block);
          v11 = v31;
        }
        else
        {
          v11 = (unsigned int *)((char *)v27 + v26);
          v31 = v11;
        }
      }
      else
      {
        v13 = sub_1800E8960(a1, &Block);
        v11 = v31;
      }
      v28 = 0;
      if ( (int)v31 - (int)Block < v23 )
        v28 = v24;
      v24 = v28;
    }
    while ( (int)v31 - (int)Block < v32 );
  }
  if ( !v13 )
  {
LABEL_50:
    (*(void (__fastcall **)(__int64))(*(_QWORD *)a1 + 40LL))(a1);
LABEL_51:
    v9 = 4;
  }
LABEL_52:
  if ( v33 )
    j_j_free_0(Block);
  if ( v39 >= 0x10 )
    sub_180024330(Buf2[0], v39 + 1, 1LL);
  return v9;
}


/* ==== 1800E6D90  GAME::GraphicsShader2::FindStyleByName(GAME::Name const &) ==== */
__int64 __fastcall GAME::GraphicsShader2::FindStyleByName(__int64 **this, const struct GAME::Name *a2)
{
  __int64 *v4; // r8
  __int64 v5; // r10
  __int64 *v6; // r9
  __int64 *i; // rax
  __int64 *v8; // rcx

  GAME::Resource::EnsureAvailable((GAME::Resource *)this);
  v4 = this[36];
  v5 = *(unsigned int *)a2;
  v6 = this[34];
  for ( i = (__int64 *)v4[2 * (v5 & (unsigned __int64)this[39])]; ; i = (__int64 *)*i )
  {
    v8 = (__int64 *)v4[2 * (v5 & (unsigned __int64)this[39])] == v6
       ? this[34]
       : *(__int64 **)v4[2 * (v5 & (unsigned __int64)this[39]) + 1];
    if ( i == v8 )
      break;
    if ( (_DWORD)v5 == *((_DWORD *)i + 4) )
      goto LABEL_10;
  }
  i = this[34];
LABEL_10:
  if ( i == v6 )
    return 0xFFFFFFFFLL;
  else
    return *((unsigned int *)i + 5);
}


/* ==== 1800E6F10  GAME::GraphicsShader2::Begin(uint) ==== */
bool __fastcall GAME::GraphicsShader2::Begin(GAME::GraphicsShader2 *this, unsigned int a2)
{
  unsigned __int64 v2; // rdi
  bool result; // al

  v2 = a2;
  GAME::Resource::EnsureAvailable(this);
  if ( v2 >= (__int64)(*((_QWORD *)this + 31) - *((_QWORD *)this + 30)) >> 6 )
    return 0;
  ++*((_DWORD *)this + 44);
  result = 1;
  *((_DWORD *)this + 46) = v2;
  *((_BYTE *)this + 180) = 1;
  return result;
}


/* ==== 1800E6F70  GAME::GraphicsShader2::Begin(void) ==== */
void __fastcall GAME::GraphicsShader2::Begin(GAME::GraphicsShader2 *this)
{
  ++*((_DWORD *)this + 44);
}

