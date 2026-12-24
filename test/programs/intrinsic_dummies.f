C     SIZE and SIZEOF of dummy arrays: constant, adjustable, (1) and (*)
      REAL A(3),B(4),D(2,3)
      INTEGER*8 L(5)
      CHARACTER*5 T(3)
      CALL CONSTB(A,D,T)
      N=4
      CALL ADJUST(B,N)
      PRINT*,N
      CALL ONE(B)
      CALL STARB(D,L,2)
      END
      SUBROUTINE CONSTB(A,D,T)
      REAL A(3),D(2,3)
      CHARACTER*5 T(3)
      REAL C(SIZE(A)),E(SIZE(D),SIZE(D,2)),G(5:4),H(SIZEOF(A))
      INTEGER S
      PARAMETER(S=SIZE(A))
      PRINT*,SIZE(A),SIZEOF(A),S,SIZE(C),SIZEOF(C),SIZE(H)
      PRINT*,SIZE(D),SIZEOF(D),SIZE(E),SIZEOF(E),SIZE(G),SIZEOF(G)
      PRINT*,SIZEOF(T),SIZEOF(T(1)),SIZEOF(T(1)(2:3))
      END
      SUBROUTINE ADJUST(A,N)
      REAL A(N),C(SIZE(A)),E(SIZEOF(A))
      PRINT*,SIZE(C),SIZEOF(A),SIZE(E),SIZEOF(A)/2
      N=2
      PRINT*,SIZE(A),SIZEOF(A)
      END
      SUBROUTINE ONE(A)
      REAL A(1),C(SIZE(A))
      PRINT*,SIZE(A),SIZEOF(A),SIZE(C)
      END
      SUBROUTINE STARB(D,L,N)
      REAL D(N,0:*)
      INTEGER*8 L(-1:N)
      PRINT*,SIZEOF(L),SIZE(D,1),SIZEOF(L)+1
      END
