C     Functions whose value is an array (ADR-060) but for reductions and
C     MATMUL.
      PROGRAM ARRFUN
      INTEGER M(2,3), N(3,2), IA(4), IB(3), IS(2), IO(3), IT(3), K
      INTEGER M3(2,3,2), IZ(0), MZ(0,3), F, CALLS
      INTEGER*1 I1(4)
      INTEGER*8 I8(3)
      REAL A(4), R(2,2)
      REAL*8 D(3)
      COMPLEX Z(3)
      COMPLEX*16 W(2)
      LOGICAL L(2,3), LV(4)
      LOGICAL*1 LB(3)
      CHARACTER*3 C(4), CM(2,2), CP(3)*2
      COMMON /CNT/ CALLS
      EXTERNAL F
      DATA M /1, 2, 3, 4, 5, 6/, IA /3, 1, 4, 1/, IB /7, 8, 9/
      DATA IS /3, 2/, IO /2, 3, 1/, IT /2, 3, 2/, I1 /1, -2, 3, -4/
      DATA I8 /4294967296_8, 2, 3/, A /1.5, 2.5, 3.5, 4.5/
      DATA D /1D0, 2D0, 3D0/, Z /(1.0,2.0), (3.0,4.0), (5.0,6.0)/
      DATA W /(1D0,-1D0), (2D0,-2D0)/, LB /.TRUE., .FALSE., .FALSE./
      DATA L /.TRUE., 2*.FALSE., 2*.TRUE., .FALSE./
      DATA LV /.TRUE., .FALSE., .TRUE., .TRUE./
      DATA C /'abc', 'de', 'f', 'ghi'/, CP /'xy', 'z', 'uv'/
      CALLS = 0
      K = 2
C     TRANSPOSE, RESHAPE
      PRINT *, TRANSPOSE(M)
      N = TRANSPOSE(M) * 10
      PRINT *, N
      PRINT *, RESHAPE(IA, (IS + 1)/2), RESHAPE(M, IS)
      M3 = RESHAPE(M, IT, PAD=IA)
      PRINT *, M3
      M3 = RESHAPE(M, SHAPE(M3), IA, IO)
      PRINT *, M3
      PRINT *, RESHAPE(SOURCE=IA, ORDER=IS - 1, SHAPE=IS, PAD=IB)
      PRINT *, RESHAPE(C, IS, PAD=CSHIFT(C, 1)), RESHAPE(I8, IS, I8*2)
      CM = RESHAPE(C, SHAPE(CM), ORDER=IS - 1)
      PRINT *, CM, TRANSPOSE(CM)
C     SPREAD
      PRINT *, SPREAD(IB, 1, 2), SPREAD(IB, 2, 2), SPREAD(5, 1, 3)
      PRINT *, SPREAD(M, K, K), SPREAD(NCOPIES=2, DIM=3, SOURCE=M)
      PRINT *, SPREAD('ab', 1, 3), SPREAD(C, 1, 2), SPREAD(IB, 1, -1)
      PRINT *, SPREAD(Z, 2, 2), SPREAD(1.5D0, 1, 2), SPREAD(LB, 1, 2)
C     PACK, UNPACK
      PRINT *, PACK(IA, IA .GT. 2), PACK(M, .TRUE.), PACK(M, .FALSE.)
      PRINT *, PACK(M, L), PACK(M, L, M(1,1)*SPREAD(9, 1, 5))
      PRINT *, PACK(M, .FALSE., IA), PACK(VECTOR=IA, MASK=L, ARRAY=M)
      PRINT *, PACK(C, LV), PACK(C, LV, C), PACK(A, A .GT. 9), PACK(Z,
     &       LB)
      PRINT *, UNPACK(IA, L, M), UNPACK(IA, L, 0), UNPACK(A, LV, -A)
      PRINT *, UNPACK(C, L, '---'), UNPACK(FIELD=W(2), MASK=LB,
     &    VECTOR=W)
C     CSHIFT, EOSHIFT
      PRINT *, CSHIFT(IA, 1), CSHIFT(IA, -1), CSHIFT(IA, 9), CSHIFT(C,
     &       K)
      PRINT *, CSHIFT(M, 1), CSHIFT(M, 1, 2), CSHIFT(M, IB - 7, 1)
      PRINT *, CSHIFT(DIM=K, ARRAY=M, SHIFT=IS), CSHIFT(I1, 1)
      PRINT *, CSHIFT(M3, M, K + 1), CSHIFT(Z, 1), CSHIFT(D, -1)
      PRINT *, EOSHIFT(IA, 1), EOSHIFT(IA, -1, 9), EOSHIFT(IA, 7, 5)
      PRINT *, EOSHIFT(M, IB - 8, IB), EOSHIFT(M, 1, DIM=2)
      PRINT *, EOSHIFT(M, IS - 3, IS, 2), EOSHIFT(M, BOUNDARY=IB,
     &       SHIFT=1)
      PRINT *, EOSHIFT(C, 1), '|', EOSHIFT(C, -2, '***'), EOSHIFT(LV, 1)
      PRINT *, EOSHIFT(Z, 1, (9.0,8.0)), EOSHIFT(W, 1), EOSHIFT(A, -1)
C     TRANSFER
      PRINT *, TRANSFER(1.0, IA), TRANSFER(IA, 1.5, 2), TRANSFER(IA, W)
      PRINT *, TRANSFER(C, 'ab'), TRANSFER(C, CP), TRANSFER(C, CP, 2)
      PRINT *, TRANSFER(A, 1), TRANSFER(Z, A), TRANSFER(I8, I1, 4)
      PRINT *, TRANSFER(SOURCE=I1, MOLD=I1, SIZE=K), TRANSFER(IZ, IA)
      PRINT *, SIZE(TRANSFER(C, IA)), TRANSFER(CP, 'a'), TRANSFER(1, C,
     &       0)
C     operands, assignments to an argument, each other's arguments
      PRINT *, CSHIFT(A, 1) - A, SUM(CSHIFT(IA, 1)*IA), -TRANSPOSE(M)
      IA = CSHIFT(IA, 1)
      PRINT *, IA
      IA = EOSHIFT(IA, 1, IA(1)) + IA
      PRINT *, IA
      R = RESHAPE(A, SHAPE(R))
      R = TRANSPOSE(R)
      PRINT *, R
      C = CSHIFT(C // 'x', 1)
      PRINT *, C
      A = PACK(TRANSPOSE(RESHAPE(CSHIFT(A, 1), SHAPE(R))), .TRUE.)
      PRINT *, A
      IF (ALL(CSHIFT(CSHIFT(IB, 1), -1) .EQ. IB)) PRINT *, 'same'
      CALL SHOW(CSHIFT(IB, 1), SIZE(IB))
      CALL SHOW(IB, SIZE(PACK(IB, IB .GT. 7)))
      WRITE (*, '(3I5)') TRANSPOSE(M), (CSHIFT(IB, K), K = 1, 2)
C     function references are evaluated once
      PRINT *, SUM(SPREAD(F(3), 1, 4) + F(2)*CSHIFT(IA, F(1)))
      PRINT *, CALLS
C     no elements
      PRINT *, CSHIFT(IZ, 1), EOSHIFT(IZ, 1, 2), TRANSPOSE(MZ),
     &       PACK(IZ, 1.EQ. 1), SIZE(SPREAD(IZ, 1, 3)),
     &    SUM(TRANSPOSE(MZ))
      PRINT *, CSHIFT(MZ, 1, 2), EOSHIFT(MZ, 1, IB), UNPACK(IA,
     &       MZ.EQ.1, 0)
      PRINT *, RESHAPE(IZ, IS, IB), SIZE(RESHAPE(IA, IS - 3))
      CALL SHAPES(M, 2, 3)
      END

      SUBROUTINE SHOW(I, N)
      INTEGER N, I(N)
      I(1) = I(1) + 1
      PRINT *, I
      END

      INTEGER FUNCTION F(I)
      INTEGER CALLS
      COMMON /CNT/ CALLS
      CALLS = CALLS + 1
      F = I
      END

C     shapes that only the run knows
      SUBROUTINE SHAPES(M, I, J)
      INTEGER*8 IA8(1)
      INTEGER I, J, M(0:I-1, J), T(J, I), V(I*J), S(2), G(I, J, I)
      CHARACTER*(4) C(J)
      T = TRANSPOSE(M)
      PRINT *, T
      V = PACK(M, .TRUE.)
      PRINT *, V, PACK(M, M .GT. I)
      S(1) = J
      S(2) = I
      T = RESHAPE(CSHIFT(V, I), S)
      PRINT *, T
      G = SPREAD(M, 3, I)
      PRINT *, CSHIFT(G, M - 1, 3), EOSHIFT(G, J - I, M, 3)
      M = CSHIFT(M, S, J - 1)
      PRINT *, M
      M = UNPACK(V, M .GT. I, M)
      PRINT *, M
      C = 'ab'
      C = CSHIFT(C(1)(1:I) // EOSHIFT(C, 1, 'wxyz'), -1)
      PRINT *, C
      PRINT *, SIZE(TRANSFER(M, IA8)), SIZE(PACK(V, V .GT. I)), SHAPE(G)
      END
