/* decompiled from Engine for patterns: ['GraphicsMesh::Initialize', 'GraphicsMesh::GetNumVertices', 'GraphicsMesh::GetFaceSet', 'GraphicsMesh::GetVerts', 'GraphicsMesh::GetFaces'] */


/* ==== 1800B5810  GAME::GraphicsMesh::Initialize(std::basic_string<char,std::char_traits<char>,std::allocator<char>> const &,void const *,int) ==== */
__int64 __fastcall GAME::GraphicsMesh::Initialize(GAME::Object *this, __int64 a2, unsigned int *a3, unsigned int a4)
{
  __int16 v8; // ax
  char v9; // cl
  unsigned int v10; // r15d
  unsigned int v11; // r14d
  unsigned int v12; // r12d
  unsigned __int8 v13; // al
  unsigned int *v14; // rdi
  __int64 v15; // rcx
  __int64 v16; // r14
  unsigned int *v17; // rdi
  float v18; // ecx
  __int64 v19; // rbx
  int v20; // eax
  char v21; // al
  int v22; // ecx
  float v23; // xmm5_4
  float v24; // xmm4_4
  float v25; // xmm3_4
  __m128 v26; // xmm8
  __m128 v27; // xmm7
  float v28; // xmm6_4
  __m128 v29; // xmm2
  __m128 v30; // xmm0
  char *ObjectName; // rax
  size_t v32; // r8
  __int64 v33; // r13
  __int64 v34; // rcx
  __int64 v35; // r12
  __int64 v36; // rax
  char *v37; // rax
  size_t v38; // r8
  __int64 v39; // rax
  int v40; // edx
  float v41; // ebx
  __int64 v42; // r12
  __int64 v43; // r14
  unsigned int v44; // ecx
  __int64 v45; // rbx
  _QWORD *v46; // rdx
  __int64 v47; // rbx
  void (__fastcall ***v48)(_QWORD, __int64); // rcx
  unsigned int v49; // ebx
  unsigned int v50; // r8d
  unsigned int v51; // ebx
  void *Block; // [rsp+38h] [rbp-89h] BYREF
  unsigned int *v53; // [rsp+40h] [rbp-81h]
  unsigned int v54; // [rsp+48h] [rbp-79h]
  char v55; // [rsp+4Ch] [rbp-75h]
  unsigned int v56; // [rsp+50h] [rbp-71h] BYREF
  int v57; // [rsp+54h] [rbp-6Dh] BYREF
  int v58; // [rsp+58h] [rbp-69h] BYREF
  _QWORD v59[2]; // [rsp+60h] [rbp-61h] BYREF
  __int64 v60; // [rsp+70h] [rbp-51h]
  unsigned __int64 v61; // [rsp+78h] [rbp-49h]
  char v62[8]; // [rsp+80h] [rbp-41h] BYREF
  __int64 v63; // [rsp+88h] [rbp-39h] BYREF
  float v64; // [rsp+98h] [rbp-29h]
  float v65; // [rsp+A4h] [rbp-1Dh]
  __int64 v66; // [rsp+A8h] [rbp-19h]
  int v67; // [rsp+128h] [rbp+67h]

  v66 = -2LL;
  if ( (*(unsigned __int8 (__fastcall **)(_QWORD))(**(_QWORD **)(*((_QWORD *)this + 16) + 88LL) + 984LL))(*(_QWORD *)(*((_QWORD *)this + 16) + 88LL)) )
    return 3LL;
  Block = a3;
  v54 = a4;
  v55 = 0;
  v8 = *(_WORD *)a3;
  v9 = *((_BYTE *)a3 + 2);
  v53 = (unsigned int *)((char *)a3 + 3);
  if ( v8 != 21325 || v9 != 72 )
  {
LABEL_93:
    (*(void (__fastcall **)(GAME::Object *))(*(_QWORD *)this + 40LL))(this);
    goto LABEL_94;
  }
  v10 = 0;
  v67 = 0;
  v11 = 0;
  v56 = 0;
  v57 = -1;
  v12 = -1;
  v58 = -1;
  v13 = *((_BYTE *)a3 + 3);
  v14 = a3 + 1;
  v53 = a3 + 1;
  if ( v13 >= 2u )
  {
    if ( a4 > 4 )
    {
      while ( 1 )
      {
        if ( (unsigned int)Block + v54 - (_DWORD)v53 < 8 )
          goto LABEL_93;
        v15 = *v14;
        v16 = (int)v14[1];
        v17 = v14 + 2;
        v53 = v17;
        if ( (unsigned int)Block + v54 - (_DWORD)v17 < (unsigned int)v16 )
          goto LABEL_93;
        if ( (_DWORD)v15 )
        {
          switch ( (_DWORD)v15 )
          {
            case 4:
              v20 = sub_1800B6150(
                      (_DWORD)this,
                      (unsigned int)&Block,
                      (unsigned int)&v56,
                      (unsigned int)&v57,
                      (__int64)&v58);
              goto LABEL_57;
            case 5:
              v20 = sub_1800B63E0(this, &Block);
              goto LABEL_57;
            case 7:
              if ( !(unsigned __int8)sub_1800B6D00(this, &Block) )
                goto LABEL_93;
              v14 = v53;
              goto LABEL_78;
            case 6:
              if ( !(unsigned __int8)sub_1800B7050(this, &Block) )
                goto LABEL_93;
              v14 = v53;
              goto LABEL_78;
            case 8:
              if ( !(unsigned __int8)sub_1800B75F0(this) )
                goto LABEL_93;
              v14 = v53;
              goto LABEL_78;
            case 9:
              if ( !(unsigned __int8)sub_1800B79C0(this, &Block) )
                goto LABEL_93;
              v14 = v53;
              goto LABEL_78;
            case 3:
              v21 = sub_1800B3560(
                      v15,
                      (char *)this + 392,
                      (char *)Block + (unsigned int)((_DWORD)v17 - (_DWORD)Block),
                      (unsigned int)v16);
              v22 = 0;
              if ( !v21 )
                v22 = 4;
              v14 = (unsigned int *)((char *)v17 + v16);
              v53 = v14;
              goto LABEL_58;
            case 0xA:
              v23 = *(float *)v17;
              v24 = *((float *)v17 + 1);
              v25 = *((float *)v17 + 2);
              v26 = (__m128)v17[3];
              v27 = (__m128)v17[4];
              v28 = *((float *)v17 + 5);
              v14 = v17 + 6;
              v29 = v27;
              v30 = v26;
              v29.m128_f32[0] = (float)(v27.m128_f32[0] + v24) * 0.5;
              v30.m128_f32[0] = (float)(v26.m128_f32[0] + v23) * 0.5;
              v64 = (float)(v28 + v25) * 0.5;
              *(_QWORD *)((char *)this + 260) = _mm_unpacklo_ps(v30, v29).m128_u64[0];
              *((float *)this + 67) = v64;
              v27.m128_f32[0] = (float)(v27.m128_f32[0] - v24) * 0.5;
              v26.m128_f32[0] = (float)(v26.m128_f32[0] - v23) * 0.5;
              v65 = (float)(v28 - v25) * 0.5;
              *((_QWORD *)this + 34) = _mm_unpacklo_ps(v26, v27).m128_u64[0];
              *((float *)this + 70) = v65;
              break;
            case 2:
              ObjectName = (char *)GAME::Object::GetObjectName(this);
              v61 = 15LL;
              v60 = 0LL;
              LOBYTE(v59[0]) = 0;
              if ( *ObjectName )
              {
                v32 = -1LL;
                do
                  ++v32;
                while ( ObjectName[v32] );
              }
              else
              {
                v32 = 0LL;
              }
              sub_180023F80(v59, ObjectName, v32);
              v33 = sub_180079ED0();
              EnterCriticalSection(*(LPCRITICAL_SECTION *)(v33 + 88));
              sub_18003CA00(v33, &v63, v59);
              v34 = v63;
              if ( v63 == *(_QWORD *)(v33 + 8) )
              {
                v35 = 0LL;
              }
              else
              {
                *(_BYTE *)(v63 + 56) = 0;
                v35 = *(_QWORD *)(v34 + 48);
              }
              LeaveCriticalSection(*(LPCRITICAL_SECTION *)(v33 + 88));
              *((_QWORD *)this + 42) = v35;
              if ( v61 >= 0x10 )
                sub_180024330(v59[0], v61 + 1, 1LL);
              if ( !*((_QWORD *)this + 42) )
              {
                v36 = (*(__int64 (__fastcall **)(_QWORD))(***((_QWORD ***)GAME::gEngine + 58) + 72LL))(**((_QWORD **)GAME::gEngine + 58));
                *((_QWORD *)this + 42) = v36;
                if ( !(*(unsigned __int8 (__fastcall **)(__int64, char *, _QWORD))(*(_QWORD *)v36 + 8LL))(
                        v36,
                        (char *)Block + (unsigned int)((_DWORD)v17 - (_DWORD)Block),
                        (unsigned int)v16) )
                {
                  v48 = (void (__fastcall ***)(_QWORD, __int64))*((_QWORD *)this + 42);
                  if ( v48 )
                  {
                    (**v48)(v48, 1LL);
                    *((_QWORD *)this + 42) = 0LL;
                  }
                  goto LABEL_94;
                }
                v37 = (char *)GAME::Object::GetObjectName(this);
                v61 = 15LL;
                v60 = 0LL;
                LOBYTE(v59[0]) = 0;
                if ( *v37 )
                {
                  v38 = -1LL;
                  do
                    ++v38;
                  while ( v37[v38] );
                }
                else
                {
                  v38 = 0LL;
                }
                sub_180023F80(v59, v37, v38);
                v39 = sub_180079ED0();
                sub_18010F220(v39, v59, *((_QWORD *)this + 42));
                if ( v61 >= 0x10 )
                  sub_180024330(v59[0], v61 + 1, 1LL);
              }
              break;
            case 0xB:
              v20 = sub_1800B8080(this, &Block);
              goto LABEL_57;
            case 0xE:
              v20 = sub_1800B8150(this, &Block);
LABEL_57:
              v14 = v53;
              v22 = v20;
LABEL_58:
              if ( v22 == 4 )
                goto LABEL_93;
              v40 = v67;
              if ( v22 )
                v40 = 1;
              v67 = v40;
              goto LABEL_78;
            case 0xC:
              if ( !(unsigned __int8)sub_1800B7F00(this, &Block) )
                goto LABEL_93;
              v14 = v53;
              goto LABEL_78;
            case 0xD:
              v61 = 15LL;
              v60 = 0LL;
              LOBYTE(v59[0]) = 0;
              v41 = *(float *)v17;
              v14 = v17 + 1;
              v53 = v14;
              v42 = LODWORD(v41);
              sub_1800BD020((char *)this + 192, LODWORD(v41));
              if ( v41 != 0.0 )
              {
                v43 = 0LL;
                do
                {
                  v44 = *v14++;
                  v53 = v14;
                  if ( v44 <= 0x100000 && (unsigned int)v14 + v44 - (_DWORD)Block <= v54 )
                  {
                    v45 = v44;
                    sub_180023F80(v59, v14, v44);
                    v14 = (unsigned int *)((char *)v14 + v45);
                    v53 = v14;
                  }
                  v46 = v59;
                  if ( v61 >= 0x10 )
                    v46 = (_QWORD *)v59[0];
                  v47 = *((_QWORD *)this + 24);
                  *(_DWORD *)(v43 + v47) = *(_DWORD *)GAME::Name::Create(v62, v46);
                  v43 += 4LL;
                  --v42;
                }
                while ( v42 );
              }
              if ( v61 >= 0x10 )
                sub_180024330(v59[0], v61 + 1, 1LL);
              goto LABEL_78;
            default:
              v14 = (unsigned int *)((char *)v17 + v16);
              break;
          }
        }
        else
        {
          v18 = *(float *)v17;
          v14 = v17 + 1;
          v53 = v14;
          if ( LODWORD(v18) > 0x100000 || (int)v14 + LODWORD(v18) - (int)Block > v54 )
            goto LABEL_78;
          v19 = LODWORD(v18);
          sub_180023F80((char *)this + 528, v14, LODWORD(v18));
          v14 = (unsigned int *)((char *)v14 + v19);
        }
        v53 = v14;
LABEL_78:
        if ( (int)v53 - (int)Block >= v54 )
        {
          v11 = v56;
          v49 = v57;
          v12 = v58;
          goto LABEL_84;
        }
      }
    }
    v49 = -1;
LABEL_84:
    if ( *((_QWORD *)this + 24) == *((_QWORD *)this + 25) )
      sub_18002E4F0((char *)this + 192, &GAME::Names::empty);
    sub_1800BAAD0(this, v11, v49, v12);
    sub_1800B5F30(this);
    v50 = *((_DWORD *)this + 46);
    if ( !v50 )
    {
LABEL_89:
      if ( *((_QWORD *)this + 73) && *((_QWORD *)this + 74) )
        *((_BYTE *)this + 576) = 1;
      v51 = v67;
      goto LABEL_95;
    }
    while ( *(int *)(*((_QWORD *)this + 22) + 72LL * v10) < (unsigned __int64)((*((_QWORD *)this + 37)
                                                                              - *((_QWORD *)this + 36))
                                                                             / 40LL) )
    {
      if ( ++v10 >= v50 )
        goto LABEL_89;
    }
    goto LABEL_93;
  }
LABEL_94:
  v51 = 4;
LABEL_95:
  if ( v55 )
    j_j_free_0(Block);
  return v51;
}


/* ==== 1800B88D0  GAME::GraphicsMesh::InitializeDefault(void) ==== */
void __fastcall GAME::GraphicsMesh::InitializeDefault(GAME::GraphicsMesh *this)
{
  *(_QWORD *)((char *)this + 260) = _mm_unpacklo_ps((__m128)0LL, (__m128)0LL).m128_u64[0];
  *((_QWORD *)this + 17) = 0LL;
  *((_DWORD *)this + 36) = 0;
  *((_DWORD *)this + 46) = 0;
  *((_DWORD *)this + 54) = 0;
  *((_QWORD *)this + 19) = 0LL;
  *((_QWORD *)this + 20) = 0LL;
  *((_QWORD *)this + 21) = 0LL;
  *((_QWORD *)this + 22) = 0LL;
  *((_QWORD *)this + 28) = 0LL;
  *((_QWORD *)this + 29) = 0LL;
  *((_DWORD *)this + 67) = 0;
  *((_QWORD *)this + 34) = _mm_unpacklo_ps((__m128)0x3F800000u, (__m128)0x3F800000u).m128_u64[0];
  *((_DWORD *)this + 70) = 1065353216;
}


/* ==== 1800BA420  GAME::GraphicsMesh::GetNumVertices(void) ==== */
__int64 __fastcall GAME::GraphicsMesh::GetNumVertices(GAME::GraphicsMesh *this)
{
  GAME::Resource::EnsureAvailable(this);
  return *((unsigned int *)this + 35);
}


/* ==== 1800BA460  GAME::GraphicsMesh::GetFaceSet(uint) ==== */
const struct GAME::GraphicsMesh::FaceSet *__fastcall GAME::GraphicsMesh::GetFaceSet(
        GAME::GraphicsMesh *this,
        unsigned int a2)
{
  GAME::Resource::EnsureAvailable(this);
  return (const struct GAME::GraphicsMesh::FaceSet *)(*((_QWORD *)this + 22) + 72LL * (a2 % *((_DWORD *)this + 46)));
}


/* ==== 1800BC5B0  GAME::GraphicsMesh::GetFaces(mem::vector<GAME::GraphicsMesh::LocalFace> &) ==== */
void __fastcall GAME::GraphicsMesh::GetFaces(__int64 a1, void **a2)
{
  GAME::Resource::EnsureAvailable((GAME::Resource *)a1);
  if ( *(_BYTE *)(a1 + 576) )
  {
    sub_1800BCC60(a2, *(unsigned int *)(a1 + 136));
    memcpy(*a2, *(const void **)(a1 + 592), 6LL * *(unsigned int *)(a1 + 136));
  }
}


/* ==== 1800BC610  GAME::GraphicsMesh::GetVerts(mem::vector<GAME::GraphicsMesh::LocalVertex> &) ==== */
void __fastcall GAME::GraphicsMesh::GetVerts(__int64 a1, void **a2)
{
  GAME::Resource::EnsureAvailable((GAME::Resource *)a1);
  if ( *(_BYTE *)(a1 + 576) )
  {
    sub_1800BCB70(a2, *(unsigned int *)(a1 + 140));
    memcpy(*a2, *(const void **)(a1 + 584), 32LL * *(unsigned int *)(a1 + 140));
  }
}

