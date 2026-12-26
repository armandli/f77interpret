C     Reductions along a dimension, places, shapes and bounds (ADR-060):
C     values with one dimension less, or one element for each dimension.
      PROGRAM ARRDIM
      INTEGER M(2,3), M3(2,3,2), IA(5), K, KK(2), IZ(0), MZ(0,3),
     &       NZ(2,0)
      INTEGER B(0:1,-1:1), I
      INTEGER*1 I1(2,2)
      REAL A(3,2), X(2,3)
      REAL*8 D(2,2)
      COMPLEX Z(3,2)
      LOGICAL L(2,3), LV(2)
      LOGICAL*1 L1(2,2)
      CHARACTER*2 C(2,2), CZ(2,0)
      DATA M /3, 1, 4, 1, 5, 9/, IA /3, 1, 4, 1, 4/, KK /1, 2/
      DATA I1 /100, 100, -3, 4/, A /1.5, -2.5, 3.0, 0.1, 0.2, 0.3/
      DATA D /3D200, 4D200, 1D-170, 1D-170/, B /6*0/
      DATA Z /(1.1,2.3), (0.7,-1.9), (2.2,0.3), 3*(1.7,0.9)/
      DATA L /.TRUE., 2*.FALSE., 3*.TRUE./, LV /.TRUE., .FALSE./
      DATA L1 /.TRUE., .FALSE., 2*.TRUE./, C /'b', 'a', 'c', 'c'/
      DO 1 I = 1, 12
    1 M3(MOD(I-1,2)+1, MOD((I-1)/2,3)+1, (I-1)/6+1) = MOD(I*7, 11)
      X = M/7.0
      K = 2
      PRINT *, SUM(M, 1), SUM(M, 2), SUM(M, K), SUM(M, DIM=1, MASK=L)
      PRINT *, SUM(M3, 1), SUM(M3, 2), SUM(M3, K + 1), SUM(SUM(M3, 1),
     &       1)
      PRINT *, SUM(I1, 1), SUM(A, 1), SUM(A, 2, A .GT. 0), SUM(Z, 1)
      PRINT *, SUM(M, 1, .FALSE.), SUM(M, K, .TRUE.), SUM(M*2 + 1, 2)
      PRINT *, PRODUCT(M, 1), PRODUCT(A, K), PRODUCT(Z, 1), PRODUCT(Z,
     &       K)
      PRINT *, PRODUCT(Z, K - 1), PRODUCT(M, MASK=L, DIM=2)
      PRINT *, MAXVAL(M, 1), MINVAL(M, DIM=2), MAXVAL(A, 2, A .LT. 1)
      PRINT *, MAXVAL(C, 1), MINVAL(C, K), MINVAL(M, 1, M .GT. 4)
      PRINT *, MAXVAL(M3, 3), MINVAL(M3, 2, M3 .GT. 3), MINVAL(I1, 2)
      PRINT *, IALL(M, 1), IANY(M, 2), IPARITY(M, K), IANY(M, 1, L)
      PRINT *, ALL(L, 1), ANY(L, 2), PARITY(L, K), COUNT(L, 1),
     &       COUNT(L, 2)
      PRINT *, KIND(ALL(L1, 1)), KIND(ALL(L1)), KIND(COUNT(L1, 1, 8))
      PRINT *, NORM2(A, 1), NORM2(X, K), NORM2(D, 1), NORM2(REAL(M3), 3)
C     places
      PRINT *, MAXLOC(IA), MINLOC(IA), MAXLOC(IA, BACK=.TRUE.)
      PRINT *, MAXLOC(M), MINLOC(M), MINLOC(M, BACK=.TRUE.), MAXLOC(M3)
      PRINT *, MAXLOC(M, M .LT. 5), MAXLOC(M, .FALSE.), MINLOC(A,
     &       A .GT. 0)
      PRINT *, FINDLOC(IA, 4), FINDLOC(IA, 4, BACK=.TRUE.), FINDLOC(M,
     &       1)
      PRINT *, FINDLOC(M, 7), FINDLOC(M, 1.0, L), FINDLOC(C, 'c')
      PRINT *, FINDLOC(L, .FALSE.), MAXLOC(C), MINLOC(C, KIND=8)
      PRINT *, MAXLOC(M, 1), MAXLOC(M, 2), MINLOC(M, K), MAXLOC(M3, 3)
      PRINT *, MAXLOC(M, 1, L), MINLOC(M, K, L, BACK=.TRUE.), MAXLOC(C,
     &       1)
      PRINT *, FINDLOC(M, 1, 1), FINDLOC(M, 1, K), FINDLOC(M, 1, 2, L)
      PRINT *, MAXLOC(M, 1, .FALSE.), KIND(MAXLOC(M, 1, KIND=8))
C     shapes and bounds
      PRINT *, SHAPE(M), SHAPE(M3), SHAPE(5), SHAPE(B), SHAPE(M, 8)
      PRINT *, LBOUND(B), UBOUND(B), LBOUND((B)), UBOUND(B + 1),
     &    UBOUND((B)),    LBOUND(MZ)
      PRINT *, UBOUND(NZ), SHAPE(TRANSPOSE(M)), UBOUND(SPREAD(B, 1, 4))
      PRINT *, LBOUND(ARRAY=(B)), UBOUND(ARRAY=(B), DIM=K)
      PRINT *, KIND(LBOUND(B, KIND=8)), KIND(SHAPE(M, KIND=1))
      PRINT *, SIZE(B, K), LBOUND(B, K), UBOUND(B, K), LBOUND(B + 1, K)
      PRINT *, SIZE(SUM(M3, 1), K), SIZE(PACK(M, M .GT. 3), 1)
      PRINT *, LEN(CSHIFT(C // 'xyz', 1)), SIZEOF(TRANSPOSE(M))
C     used in expressions and statements
      M = M - SPREAD(MAXVAL(M, 1), 1, 2)
      PRINT *, M
      KK = SUM(M, 2)
      PRINT *, KK, SUM(M, 1)*SUM(M, 1), SUM(SUM(M, 2)), MAXVAL(SUM(M,
     &       1))
      KK = MAXLOC(M)
      PRINT *, KK, M(KK(1), SUM(MAXLOC(M, MASK=L)) - 1)
      IF (ALL(MAXLOC(M) .EQ. KK) .AND. ANY(SUM(M, 1) .LT. 0)) PRINT *,
     &       'ok'
      LV = ANY(M .LT. -3, 2)
      PRINT *, LV, .NOT. ALL(M .LT. 0, 1)
      CALL SHOW(SUM(M, 1), SIZE(M, 2))
C     no elements
      PRINT *, SUM(MZ, 1), SUM(MZ, 2), MAXVAL(NZ, 2), MAXLOC(NZ),
     &       ALL(MZ .EQ. 1, 1), MAXLOC(IZ), MINLOC(NZ, 2),
     &       COUNT(NZ .EQ. 1, 2)
      PRINT *, ICHAR(MAXVAL(CZ, 2)), PRODUCT(NZ, 1), SHAPE(SUM(NZ, 1))
      CALL SHAPES(M, 2, 3, 1)
      END

      SUBROUTINE SHOW(I, N)
      INTEGER N, I(N)
      I(1) = -I(1)
      PRINT *, I
      END

C     shapes that only the run knows, some of them only by the rank
      SUBROUTINE SHAPES(M, I, J, K)
      INTEGER I, J, K, M(I, -1:J-2), R(J), S(I)
      REAL X(J, I, I)
      R = SUM(M, K)
      PRINT *, R, SHAPE(M), LBOUND(M), UBOUND(M)
      S = COUNT(M .LT. 0, K + 1)
      PRINT *, S, MAXLOC(M), MAXLOC(M, K), MAXLOC(M, K + 1, M .LT. -1)
      X = SPREAD(TRANSPOSE(M), K + 2, I)*0.3
      PRINT *, SUM(X, K), SUM(X, K + 1), SUM(X, K + 2), NORM2(X, K)
      END
