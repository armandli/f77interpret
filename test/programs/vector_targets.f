      PROGRAM VECTGT
C     vector subscripts in what gets values
      INTEGER A(5), B(5), IS(2), IB(3), M(3,4), IK(4), I, K, NF, SETA
      INTEGER NP(2)
      INTEGER*2 I2(5)
      REAL X(5)
      COMPLEX*16 W(3)
      LOGICAL L(3)
      CHARACTER*4 C(3)
      CHARACTER*20 LINE
      EXTERNAL NF, SETA
      PARAMETER (NP=[3,1])
      COMMON /Q/ A, IS
      DATA B /1,2,3,4,5/, IB /3,1,2/, IK /4,3,2,1/
      DATA X /1.5,2.5,3.5,4.5,5.5/, L /3*.TRUE./, I2 /1,2,3,4,5/
      DATA W /(1,2),(3,4),(5,6)/, C /'abcd','efgh','ijkl'/
      A = B*10
      IS = [2,3]
      M = 0
C     scalars and arrays
      A(IS) = 0
      PRINT *, A
      A(IS+1) = [7,8]
      PRINT *, A
      A(NP) = B(4:5)
      PRINT *, A
      A(PACK(B,B.GT.3)) = -1
      PRINT *, A
      A(IS) = X(IS)
      X(IS) = 9
      PRINT *, A, X
      M(IS,[1,4]) = 5
      M(1,IK) = IK
      M(3:1:-2,IS) = RESHAPE([1,2,3,4],[2,2])
      PRINT *, M
      L(IS) = A(IS) .GT. 2
      I2(IS) = I2(IS)*2_2
      W(IB) = W
      PRINT *, L, I2, W
C     texts
      C(IS)(2:2) = 'z'
      PRINT *, C
      C(IB) = ['p ','qr','st']
      PRINT *, C
      C(IS)(2:) = C([2,1])(1:1)
      PRINT *, C
C     the same elements on both sides
      A = B*10
      A([2,1]) = A([1,2])
      PRINT *, A
      A(IS+1) = A(IS)
      PRINT *, A
      A(IB) = A(1:3)*2 + A(IB)
      PRINT *, A
      M(:,IS) = M(:,IS([2,1]))
      M(IB,:) = M
      PRINT *, M
      IB(IB) = IB*10
      PRINT *, IB
      IK(IK) = 5 - IK
      IK(IK) = IK(IK(IK))
      PRINT *, IK
C     an element that occurs twice keeps the last value
      IS = 4
      A(IS) = [111,222]
      PRINT *, A
C     no elements
      A(IS(2:1)) = 5
      M(IS(1:0),:) = 6
      PRINT *, A, SUM(M)
C     order of evaluation
      M([NF(1),NF(2)],NF(3)) = NF(4)
      M(NF(1):NF(2),[NF(3)]) = 1
      M([NF(1),NF(2)],NF(3)) = M([NF(2),NF(3)],NF(1)) + NF(4)
      PRINT *, M
C     a function changes the subscripts and the array
      A = B
      IS = [1,2]
      A(IS) = SETA(1)
      PRINT *, A, IS
      IS = [1,2]
      A(IS+1) = B(1:2) + SETA(1)
      PRINT *, A, IS
C     READ
      IS = [2,3]
      IB = [3,1,2]
      LINE = '2 3 1 8 9'
      READ (LINE,*) IB(IB), A(IS)
      PRINT *, IB, A
      READ (LINE,'(3I2)') M(IB,2)
      READ (LINE,'(2A1)') C(IS)(4:4)
      READ (LINE,*) (A(IB(I:I+1)), I=1,2)
      PRINT *, M(:,2), C, A
      OPEN (10, STATUS='SCRATCH', FORM='UNFORMATTED')
      WRITE (10) B(IB)
      REWIND 10
      READ (10) A(IB)
      CLOSE (10)
      PRINT *, A(1:3)
C     not copied back
      X = 5
      CALL RANDOM_NUMBER(X(IS))
      CALL CLEAR(X(IS), A(IB))
      PRINT *, X, A
      DO 10 K = 1, 3
        A(IB(1:K)) = A(IB(K:1:-1)) + K
        PRINT *, A
   10 CONTINUE
      END
      INTEGER FUNCTION NF(I)
      PRINT *, 'NF', I
      NF = I
      END
      INTEGER FUNCTION SETA(I)
      COMMON /Q/ A, IS
      INTEGER A(5), IS(2)
      A = A*10
      IS = IS + 2
      SETA = I
      END
      SUBROUTINE CLEAR(Y, J)
      REAL Y(2)
      INTEGER J(3)
      Y = 0
      J = 0
      END
