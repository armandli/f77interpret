C     MATMUL (ADR-060): types, shapes, the order in which gfortran adds.
      PROGRAM MATPRO
      INTEGER M(2,3), N(3,2), IB(2), IC(3), MZ(2,0), NZ(0,3), I, J
      INTEGER*1 I1(2,2)
      INTEGER*8 I8(3,2)
      REAL A(9,11), B(11,10), C(9,10), X(11), Y(9), Q(2,2), AT(11,9)
      REAL*8 D(9,11), E(11,10), G(9,10), DX(11)
      COMPLEX Z(5,6), U(6,5), V(5,5)
      COMPLEX*16 W(5,6), WU(6,5)
      LOGICAL L(2,2), LV(2)
      LOGICAL*1 L1(2,2)
      DATA M /1, 2, 3, 4, 5, 6/, N /6, 5, 4, 3, 2, 1/, IB /1, 2/
      DATA I1 /100, 2, 3, 4/, Q /1.5, 2.5, 3.5, 4.5/
      DATA L /.TRUE., 2*.FALSE., .TRUE./, LV /.FALSE., .TRUE./
      DATA L1 /.FALSE., 3*.TRUE./
      DO 1 J = 1, 11
      X(J) = MOD(J*77, 31)/7.0
      DX(J) = MOD(J*77, 31)/7D0
      DO 1 I = 1, 9
      Y(I) = MOD(I*13, 17)/3.0 - 2
      A(I,J) = MOD(I*37 + J*41, 101)/13.0 - 2
      AT(J,I) = A(I,J)
    1 D(I,J) = MOD(I*37 + J*41, 101)/13D0 - 2
      DO 2 J = 1, 10
      DO 2 I = 1, 11
      B(I,J) = MOD(I*31 + J*47, 103)/17.0 - 3
    2 E(I,J) = MOD(I*31 + J*47, 103)/17D0 - 3
      DO 3 J = 1, 6
      DO 3 I = 1, 5
      Z(I,J) = CMPLX(MOD(I*7 + J*5, 11)/3.0, MOD(I*3 + J*2, 7)/9.0 - 1)
      U(J,I) = CMPLX(MOD(I*5 + J*3, 13)/7.0, MOD(I*2 + J*7, 5)/3.0)
      W(I,J) = DCMPLX(MOD(I*7 + J*5, 11)/3D0, MOD(I*3 + J*2, 7)/9D0)
    3 WU(J,I) = DCMPLX(MOD(I*5 + J*3, 13)/7D0, MOD(I*2 + J*7, 5)/3D0)
      I8 = N*4294967296_8
      PRINT *, MATMUL(M, N), MATMUL(N, M)
      PRINT *, MATMUL(IB, M), MATMUL(N, IB), MATMUL(M, N) + 1
      PRINT *, MATMUL(I1, I1), MATMUL(I1, IB), MATMUL(M, I8)
      PRINT *, MATMUL(Q, IB), MATMUL(IB, DBLE(Q)), MATMUL(Q,
     &    (0.0,1.0)*Q)
      PRINT *, MATMUL(L, L1), MATMUL(L, LV), MATMUL(LV, L1), MATMUL(L1,
     &    L1)
      PRINT *, MATMUL(MATRIX_B=N, MATRIX_A=M), KIND(MATMUL(L1, L1))
      PRINT *, MATMUL(A, B)
      PRINT *, MATMUL(A, X), MATMUL(X, B)
      PRINT *, MATMUL(D, E)
      PRINT *, MATMUL(D, X), MATMUL(DX, B), MATMUL(A, E(1,1)*B)
      PRINT *, MATMUL(Z, U), MATMUL(W, WU)
      PRINT *, MATMUL(Z, WU), MATMUL(Z, B(1,1)*REAL(U))
C     the transposed matrix itself, or a copy
      PRINT *, MATMUL(TRANSPOSE(AT), B), MATMUL(TRANSPOSE((AT)), B)
      PRINT *, MATMUL(TRANSPOSE(B), TRANSPOSE(A)), MATMUL(TRANSPOSE(A),
     &    Y)
      PRINT *, MATMUL(TRANSPOSE(CSHIFT(AT, 1, 2)), B)
      CALL COPIES
      PRINT *, MATMUL(X, TRANSPOSE(A)), MATMUL(TRANSPOSE(Z),
     &    TRANSPOSE(U))
C     assigned to an argument, within expressions
      IB = MATMUL(MATMUL(M, N), IB)
      PRINT *, IB
      Q = MATMUL(Q, Q)
      Q = MATMUL(TRANSPOSE(Q), Q)
      PRINT *, Q
      IC = MATMUL(TRANSPOSE(M), IB)
      PRINT *, IC, SUM(MATMUL(M, N) + 1), DOT_PRODUCT(IC, MATMUL(N, IB))
      C = MATMUL(A, B)
      G = MATMUL(D, E)
      V = MATMUL(Z, U)
      PRINT *, MAXVAL(ABS(C - G)) .LT. 1E-3, SUM(V)
C     no elements
      PRINT *, MATMUL(MZ, NZ), MATMUL(IB, MZ), SIZE(MATMUL(IC,
     &    TRANSPOSE(NZ))), MATMUL(NZ, IC)
      CALL PRODUCTS(A, B, 9, 11, 10)
      END

      SUBROUTINE PRODUCTS(A, B, L, M, N)
      INTEGER L, M, N
      REAL A(L,M), B(M,N), C(L,N)
      C = MATMUL(A, B)
      PRINT *, C
      B = MATMUL(TRANSPOSE(A(1,1)*A), C)
      PRINT *, B
      END

C     which forms of a transposed argument are the matrix itself: the last
C     bits differ from those with a copy
      SUBROUTINE COPIES
      INTEGER I, J
      REAL P(9,40), T(7,40), C(9,7), D(9,7)
      DO 1 J = 1, 40
      DO 2 I = 1, 9
    2 P(I,J) = MOD(I*37 + J*41, 101)/13.0 - 2
      DO 1 I = 1, 7
    1 T(I,J) = MOD(I*31 + J*47, 103)/17.0 - 3
      C = MATMUL(P, TRANSPOSE(T))
      PRINT *, C
      D = MATMUL(P, (TRANSPOSE(T)))
      PRINT *, COUNT(D .NE. C), D
      D = MATMUL(MATRIX_B=(TRANSPOSE(T)), MATRIX_A=P)
      PRINT *, COUNT(D .NE. C)
      D = MATMUL(P, TRANSPOSE(MATRIX=(T)))
      PRINT *, COUNT(D .NE. C)
      D = MATMUL(P, TRANSPOSE(TRANSPOSE(TRANSPOSE(T))))
      PRINT *, COUNT(D .NE. C)
      D = MATMUL(P, TRANSPOSE(TRANSPOSE((TRANSPOSE(T)))))
      PRINT *, COUNT(D .NE. C)
      D = MATMUL(P, TRANSPOSE((TRANSPOSE(TRANSPOSE(T)))))
      PRINT *, COUNT(D .NE. C)
      D = MATMUL(P, TRANSPOSE(TRANSPOSE(TRANSPOSE((T)))))
      PRINT *, COUNT(D .NE. C)
      D = MATMUL(P, TRANSPOSE(TRANSPOSE(TRANSPOSE(CSHIFT(T, 0)))))
      PRINT *, COUNT(D .NE. C)
      END
