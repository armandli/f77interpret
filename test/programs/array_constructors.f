C     array constructors: types, kinds of items, uses
      INTEGER IA(3), M(2,3), IB(3)
      INTEGER*8 K8
      REAL A(3)
      DOUBLE PRECISION D(2)
      COMPLEX Z(2)
      LOGICAL T(3)
      CHARACTER C(3)*3, W*6, F*3
      EXTERNAL F
      COMMON /N/ I
      TRI(X) = X + SUM([(X*J, J=1,3)])
      DATA IA /1,2,3/, M /1,2,3,4,5,6/, C /'abc','def','ghi'/
      K = 2
      K8 = 5
      I = 77
      W = 'uvwxyz'
C     forms
      PRINT *, 'FORMS'
      PRINT *, (/1,2,3/), [1,2,3], (/ [1,2], 3 /), [(/1,2/), 3]
      PRINT *, ( / 1/2, 4/2 / ), (/(4)/(2)/), (/'a'//'b'/)
      WRITE(*,*) (/1,2/)
      WRITE(*,*) ((/I,2/), I=1,2)
      PRINT *, [(1.,2.), (3.,4.)], (/(1.,2.)/), [COMPLEX :: (1.,2.)]
      PRINT *, [1,
     &  2, (I, I=3,4),
     &  5]
      WRITE(*,10) [1,2]
10    FORMAT(/I3/I3/)
C     types
      PRINT *, 'TYPES'
      PRINT *, [K8,2_8], [1_2,2_2], [1.D0,2.D0], [.TRUE.,.FALSE.]
      PRINT *, [REAL :: 1,2.5D0,K], [REAL(8) :: 1,2], [INTEGER ::
     &  1.9,-1.9,(3.,4.)], [REAL(KIND=8) :: 1]
      PRINT *, [DOUBLE PRECISION :: 1], [COMPLEX :: 1,(2.,3.)],
     &  [COMPLEX(8) :: 1], [LOGICAL(1) :: .TRUE.], [INTEGER(8) :: 1]
      PRINT *, [CHARACTER(5) :: C,'z'], '|',
     &  [CHARACTER(LEN=2) :: 'a','bcd'], '|', [CHARACTER*2 :: 'xyz'],
     &  [CHARACTER :: 'pq'], '|'
      PRINT *, [CHARACTER(K) :: W,C(1)], LEN([CHARACTER(K) :: W])
      PRINT *, [REAL :: [INTEGER :: 1.5,2.5], 7.5]
C     items
      PRINT *, 'ITEMS'
      PRINT *, [IA,M], [M(:,2),IA(3:1:-1)], [IA*2,SUM(IA)]
      PRINT *, [(I, I=1,3)], [(I, I=5,1,-2)], [((I*J, I=1,J), J=1,3)]
      PRINT *, [(M(:,I), I=1,2)], [(SUM(M(I,:)+1), I=1,2)]
      PRINT *, [(MATMUL(M(:,I:I+1), [I,1]), I=1,2)]
      PRINT *, [(SUM([(I, I=1,I)]), I=1,4)], I
      PRINT *, [(W(I:I), I=6,1,-1)], [W(1:K),W(K+1:4)], [F(1),F(4)]
      PRINT *, [(IA(1:I), I=1,3)], [(I, I=I,I+2)], [(9, I=1,0)], I
C     empty
      PRINT *, 'EMPTY'
      K = 0
      PRINT *, [INTEGER ::], SIZE([REAL ::]), SUM([INTEGER ::]),
     &  ANY([LOGICAL ::]), ALL([LOGICAL ::]), LEN([CHARACTER(4) ::]),
     &  SIZE([(I, I=1,K)]), SUM([(I, I=1,K)]), [(I, I=1,K)]
C     expressions and functions
      PRINT *, 'USES'
      PRINT *, [1,2,3]*IA + 1, ABS([-1,2]), [1,2] .EQ. [2,2]
      PRINT *, RESHAPE([1,2,3,4], [2,2]), CSHIFT([1,2,3], 1),
     &  PACK(IA, [.TRUE.,.FALSE.,.TRUE.]), MERGE([1,2],[3,4],
     &  [.TRUE.,.FALSE.])
      PRINT *, MAXLOC([3,9,2]), DOT_PRODUCT([1,2,3], IA),
     &  SUM(IA, [(I.NE.2, I=1,3)]), SPREAD([1,2], 1, 2)
      PRINT *, SIZE([1,2,3]), SHAPE([1,2]), UBOUND([1,2,3], 1),
     &  KIND([1.D0]), LEN(['ab','cd']), RANK([1]), SIZEOF([1,2])
      PRINT *, TRANSFER([1.0,2.0], [1]), INDEX(['abc','bca'], 'a')
      PRINT *, TRI(2.), TRI(1.)
C     assignments
      IB = [IA(3),IA(1),IA(2)]
      IB = [IB(3),IB(1),IB(2)]
      PRINT *, IB
      A = [1,2,3]
      A(2:3) = [A(1),A(2)]*0.5
      D = [(I*1.5D0, I=1,2)]
      Z = [(1.,2.), Z(1)*0]
      T = [.TRUE., .NOT.T(1), IA(1).EQ.1]
      C = [C(3),C(1),C(2)]
      PRINT *, A, D, Z(1), T(1), T(3), C
C     arguments, formats
      CALL SHOW([1,2,3], 3)
      CALL SHOW([(I*I, I=1,5)], 5)
      CALL TEXTS([CHARACTER(4) :: 'a','bcdef'], 2)
      WRITE(*, ['(I3,I4)']) 7, 8
      WRITE(*, ['(1X,', 'I3) ']) 9
      DO 20 I=1,SIZE([1,2])
        IF (ANY([1,3].EQ.I)) PRINT *, 'I', I
20    CONTINUE
      END

      SUBROUTINE SHOW(K, N)
      INTEGER K(N)
      PRINT *, 'SHOW', K, [K(N),K(1)]
      END

      SUBROUTINE TEXTS(C, N)
      CHARACTER*(*) C(N)
      PRINT *, LEN(C), '|', C, '|', [C(2),C(1)], '|'
      END

      CHARACTER*3 FUNCTION F(I)
      F = 'abcdefgh'(I:)
      END
